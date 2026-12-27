// Measure playback progress with silence. A slow video consumer never owns the PCM.
#include <alsa/asoundlib.h>
#include <poll.h>
#include <errno.h>
#include <time.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/eventfd.h>
#include <unistd.h>

enum { RATE=48000, FRAME=RATE/60, END=RATE/2 };
static int tick;
static atomic_uint played;
static unsigned skipped, presented;

static int64_t clock_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC,&ts)) return -1;
    return ts.tv_sec*1000LL+ts.tv_nsec/1000000;
}

static void *video(void *unused) {
    (void)unused;
    unsigned last=0;
    for (;;) {
        struct pollfd p={tick,POLLIN,0};
        uint64_t count;
        int64_t begin=clock_ms();
        if (begin<0) return NULL;
        for (;;) {
            int64_t now=clock_ms();
            if (now<begin || now-begin>=1000) return NULL;
            int ready=poll(&p,1,1000-(int)(now-begin));
            if (ready<0 && errno==EINTR) continue;
            if (ready!=1 || !(p.revents&POLLIN)) return NULL;
            ssize_t n=read(tick,&count,sizeof count);
            if (n<0 && (errno==EINTR || errno==EAGAIN)) continue;
            if (n!=sizeof count) return NULL;
            break;
        }
        unsigned cursor=atomic_load(&played);
        unsigned due=cursor/FRAME;
        if (due>last) {
            skipped+=due-last-1;
            presented++;
            last=due;
            if (presented==4) usleep(80000); // exercise stale-frame skipping
        }
        if (cursor>=END) return &presented;
    }
}

#define PCM(expr) do { long rc=(expr); if (rc<0) { \
    fprintf(stderr,"%s failed (%s)\n",#expr,snd_strerror(rc)); return 1; } } while (0)

int main(int argc, char **argv) {
    if (argc!=2 || (strncmp(argv[1],"hw:",3) && strncmp(argv[1],"hdmi:",5))) return 2;
    snd_pcm_t *pcm;
    PCM(snd_pcm_open(&pcm,argv[1],SND_PCM_STREAM_PLAYBACK,SND_PCM_NONBLOCK));
    PCM(snd_pcm_set_params(pcm,SND_PCM_FORMAT_S16_LE,SND_PCM_ACCESS_RW_INTERLEAVED,2,RATE,0,20000));
    snd_pcm_uframes_t capacity,period;
    PCM(snd_pcm_get_params(pcm,&capacity,&period));
    static const int16_t silence[2048][2]={0};
    if (!period || period>2048 || capacity<2*period) return 1;
    snd_pcm_sw_params_t *sw;
    snd_pcm_sw_params_alloca(&sw);
    PCM(snd_pcm_sw_params_current(pcm,sw));
    PCM(snd_pcm_sw_params_set_tstamp_mode(pcm,sw,SND_PCM_TSTAMP_ENABLE));
    PCM(snd_pcm_sw_params_set_tstamp_type(pcm,sw,SND_PCM_TSTAMP_TYPE_MONOTONIC));
    PCM(snd_pcm_sw_params_set_avail_min(pcm,sw,period));
    PCM(snd_pcm_sw_params(pcm,sw));
    snd_pcm_status_t *status;
    snd_pcm_status_alloca(&status);
    pthread_t thread;
    tick=eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK);
    if (tick<0 || pthread_create(&thread,NULL,video,NULL)) return 1;
    long submitted=0, cursor=0;
    int64_t start=0,now=0;
    unsigned wakes=0;
    while (cursor<END && submitted<2*RATE) {
        int64_t begin=clock_ms();
        if (begin<0) return 1;
        long n;
        for (;;) {
            int64_t t=clock_ms();
            if (t<begin || t-begin>=250) return 1;
            int ready=snd_pcm_wait(pcm,250-(int)(t-begin));
            if (ready==-EINTR || ready==-EAGAIN) continue;
            if (ready!=1) return 1;
            n=snd_pcm_writei(pcm,silence,period);
            if (n!=-EINTR && n!=-EAGAIN) break;
        }
        PCM(n);
        if (!n) return 1;
        submitted+=n;
        PCM(snd_pcm_status(pcm,status));
        if (snd_pcm_status_get_state(status)==SND_PCM_STATE_PREPARED) continue;
        if (snd_pcm_status_get_state(status)!=SND_PCM_STATE_RUNNING) return 1;
        long pos=submitted-snd_pcm_status_get_delay(status);
        snd_htimestamp_t stamp;
        snd_pcm_status_get_htstamp(status,&stamp);
        int64_t ns=stamp.tv_sec*1000000000LL+stamp.tv_nsec;
        if (ns<now || pos<cursor || pos>submitted) return 1;
        if (!start) start=ns;
        now=ns;
        if (pos==cursor) continue;
        cursor=pos;
        wakes++;
        atomic_store(&played,(unsigned)cursor);
        while (eventfd_write(tick,1)) { if (errno!=EINTR) return 1; }
    }
    PCM(snd_pcm_drop(pcm));
    PCM(snd_pcm_close(pcm));
    void *done;
    if (pthread_join(thread,&done) || !done) return 1;
    close(tick);
    printf("ALSA period=%lu capacity=%lu played=%ld elapsed_us=%lld updates=%u "
           "video_ticks=%u skipped=%u\n",period,capacity,cursor,(long long)(now-start)/1000,
           wakes,presented,skipped);
    return !(now-start>400000000 && now-start<600000000 && skipped>=3 &&
             presented>=20 && presented+skipped==cursor/FRAME);
}
