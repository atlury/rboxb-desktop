// The device owns time. A late renderer reads the newest index, never a queue of stale frames.
#define _GNU_SOURCE
#include "session.h"
#include <sys/socket.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <unistd.h>
#include "documents.h"

enum { RATE=48000, STEP=RATE/10, MAX_SECONDS=30, FINISHED=10000 };
static atomic_int position,running;
static int audio=-1,video=-1,tick;
static unsigned total;
static atomic_int level=10;
static unsigned route;
int media_adjust(const char *cmd,unsigned char *out) {
    int v=atomic_load(&level);
    if (!strcmp(cmd,"louder")) { if (v<10) v++; }
    else if (!strcmp(cmd,"softer")) { if (v) v--; }
    else if (!strcmp(cmd,"output")) {
        if (atomic_load(&running)) return -1;
        route=(route+1)%3;
    } else if (strcmp(cmd,"audio")) return -1;
    atomic_store(&level,v);
    out[0]=v;out[1]=route;
    return 2;
}

static void notify_frame(int value) {
    atomic_store(&position,value);
    uint64_t one=1;
    if (TEMP_FAILURE_RETRY(write(tick,&one,sizeof one))<0 && errno!=EAGAIN) atomic_store(&position,-1);
}

// Private worker socket, one outstanding record. Clock replies count heard frames.
enum { ROUTE_REFUSED=-2 };
static int exchange(int fd,const void *p,size_t n) {
    uint32_t ack;
    if (TEMP_FAILURE_RETRY(send(fd,p,n,MSG_NOSIGNAL))!=(ssize_t)n ||
        TEMP_FAILURE_RETRY(recv(fd,&ack,sizeof ack,MSG_TRUNC))!=sizeof ack) return -1;
    if (ack==UINT32_MAX) return ROUTE_REFUSED;
    return ack>total+RATE?-1:(int)ack;
}

static int play(int channel) {
    unsigned char sink=4+route;
    int reply=exchange(channel,&sink,1);
    if (reply) return reply==ROUTE_REFUSED?ROUTE_REFUSED:-1;
    unsigned shown=0;
    for (unsigned sent=0;sent<total+RATE;sent+=960) {
        int16_t buf[960][2]={0};
        if (sent<total && TEMP_FAILURE_RETRY(pread(audio,buf,sizeof buf,44+sent*4))!=sizeof buf) return -1;
        int gain=atomic_load(&level);
        if (gain<10) for (int i=0;i<960;i++) for (int j=0;j<2;j++) buf[i][j]=(int)buf[i][j]*gain/10;
        if (exchange(channel,buf,sizeof buf)) return -1;
        if (sent<960) continue;
        if (sent==960 && exchange(channel,"\1",1)) return -1;
        int heard=exchange(channel,"\2",1);
        if (heard<0 || (unsigned)heard>sent+960) return -1;
        if ((unsigned)heard>=total)
            return exchange(channel,"\3",1)?-1:FINISHED+(int)((total-1)/STEP);
        if ((unsigned)heard/STEP>shown) notify_frame(shown=(unsigned)heard/STEP);
    }
    return -1;
}

void media_loop(int work,int event,int channel) {
    tick=event;
    uint64_t one;
    while (TEMP_FAILURE_RETRY(read(work,&one,sizeof one))==sizeof one) {
        if (!atomic_load(&running)) break;
        int result=channel<0?-1:play(channel);
        // Only an explicit route rejection leaves the worker ready for a new
        // request. Without sequence numbers a late reply cannot be matched.
        if (result==-1 && channel>=0) {
            close(channel);
            channel=-1;
        }
        notify_frame(result<0?-1:result);
        atomic_store(&running,0);
    }
}

static int regular(int d,const char *name,off_t *bytes) {
    int fd=openat(d,name,O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
    if (fd<0) return -1;
    struct stat st;
    if (fstat(fd,&st) || !S_ISREG(st.st_mode) || (st.st_mode&077) ||
        st.st_uid!=geteuid() || st.st_nlink!=1) { close(fd); return -1; }
    *bytes=st.st_size;
    return fd;
}

static unsigned le32(const unsigned char *p) {
    return p[0]|(p[1]<<8)|(p[2]<<16)|((unsigned)p[3]<<24);
}

// Canonical 44-byte PCM header. Reject unsupported chunks and mismatched pairs.
int media_start(int d,int work) {
    if (atomic_load(&running)) return -1;
    if (audio>=0) close(audio);
    if (video>=0) close(video);
    off_t a=0,v=0;
    audio=regular(d,"Clip.wav",&a);
    video=regular(d,"Clip.rgb",&v);
    unsigned char h[44];
    if (audio<0 || video<0 || a<44+4*STEP || a>44+4*RATE*MAX_SECONDS ||
        read_full(audio,h,sizeof h) || memcmp(h,"RIFF",4) || le32(h+4)!=a-8 ||
        memcmp(h+8,"WAVEfmt ",8) || le32(h+16)!=16 || le32(h+20)!=0x00020001 ||
        le32(h+24)!=RATE || le32(h+28)!=RATE*4 || le32(h+32)!=0x00100004 ||
        memcmp(h+36,"data",4) || le32(h+40)!=a-44 || (a-44)%(4*STEP) ||
        v!=(a-44)/(4*STEP)*RGB_BYTES) goto reject;
    total=(a-44)/4;
    atomic_store(&position,0);
    atomic_store(&running,1);
    uint64_t one=1;
    if (TEMP_FAILURE_RETRY(write(work,&one,sizeof one))==sizeof one) return 0;
    atomic_store(&running,0);
reject:
    if (audio>=0) close(audio);
    if (video>=0) close(video);
    audio=video=-1;
    total=0;
    atomic_store(&position,-1);
    return -1;
}

int media_read(unsigned char *dst) {
    int pos=atomic_load(&position);
    if (pos<0 || video<0 || TEMP_FAILURE_RETRY(pread(video,dst,RGB_BYTES,(pos%FINISHED)*RGB_BYTES))!=RGB_BYTES) return -1;
    return pos;
}
