// The device owns time. A late renderer reads the newest index, never a queue of stale frames.
#define _GNU_SOURCE
#include "session.h"
#include <alsa/asoundlib.h>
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
static const char *const sinks[]={"hdmi:CARD=vc4hdmi,DEV=0","hw:CARD=Headphones,DEV=0","default"};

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

static void play(void) {
    snd_pcm_t *pcm=NULL;
    const char *sink=sinks[route];
    int result=-1;
    if (snd_pcm_open(&pcm,sink,SND_PCM_STREAM_PLAYBACK,SND_PCM_NONBLOCK)<0) goto end;
    if (snd_pcm_set_params(pcm,SND_PCM_FORMAT_S16_LE,SND_PCM_ACCESS_RW_INTERLEAVED,
                           2,RATE,0,40000)<0) goto end;
    snd_pcm_uframes_t capacity,period;
    if (snd_pcm_get_params(pcm,&capacity,&period)<0 || !period || capacity<period) goto end;
    long submitted=0,shown=0,base=0;
    int retries=0,underruns=0;
    while (submitted<(long)total+RATE) {
        int16_t buf[960][2]={0};
        if (!atomic_load(&running)) goto end;
        long rc=snd_pcm_wait(pcm,250);
        if (rc!=1) goto recover;
        if (submitted<total) {
            size_t n=total-submitted<960?total-submitted:960;
            if (TEMP_FAILURE_RETRY(pread(audio,buf,n*4,44+submitted*4))!=(ssize_t)n*4) goto end;
        }
        int gain=atomic_load(&level);
        if (gain<10) for (int i=0;i<960;i++) for (int j=0;j<2;j++) buf[i][j]=(int)buf[i][j]*gain/10;
        rc=snd_pcm_writei(pcm,buf,960);
        if (rc<=0) goto recover;
        submitted+=rc;
        if (snd_pcm_state(pcm)==SND_PCM_STATE_PREPARED) {
            if ((unsigned long)(submitted-base)<capacity-period+1 && submitted<total) continue;
            rc=snd_pcm_start(pcm);
            if (rc<0) goto recover;
        }
        snd_pcm_sframes_t queued;
        rc=snd_pcm_delay(pcm,&queued);
        if (rc<0) goto recover;
        if (queued<0 || queued>submitted-base) goto end;
        retries=0;
        long heard=submitted-queued;
        if (heard>=total) { result=FINISHED+(total-1)/STEP; break; }
        if (heard/STEP>shown) {
            shown=heard/STEP;
            notify_frame(shown);
        }
        continue;
recover:
        if ((rc==-EINTR || rc==-EAGAIN) && ++retries<=8) continue;
        if (rc!=-EPIPE || ++underruns>3 || snd_pcm_prepare(pcm)<0) goto end;
        base=submitted; // No queued samples survived the underrun.

    }
end:
    if (pcm) { snd_pcm_drop(pcm); snd_pcm_close(pcm); }
    notify_frame(result);
    atomic_store(&running,0);
}

// Only this thread talks to ALSA. It sleeps until a complete pair is ready.
void media_loop(int work,int event) {
    tick=event;
    uint64_t one;
    while (TEMP_FAILURE_RETRY(read(work,&one,sizeof one))==sizeof one) {
        if (!atomic_load(&running)) break;
        play();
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
