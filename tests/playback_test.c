// Exercise the real filtered service and frame protocol with a private ALSA null PCM.
#include "../platform/panel.c"
#include <assert.h>
#include <stddef.h>
#include <alsa/asoundlib.h>

// One recoverable fault at each stage in the forked broker's PCM loop.
static unsigned *injected;
int __real_snd_pcm_wait(snd_pcm_t *,int);
int __wrap_snd_pcm_wait(snd_pcm_t *p,int ms) {
    if (!*injected) { ++*injected; return -EINTR; }
    return __real_snd_pcm_wait(p,ms);
}
snd_pcm_sframes_t __real_snd_pcm_writei(snd_pcm_t *,const void *,snd_pcm_uframes_t);
snd_pcm_sframes_t __wrap_snd_pcm_writei(snd_pcm_t *p,const void *buf,snd_pcm_uframes_t n) {
    if (*injected==1) { ++*injected; return -EAGAIN; }
    return __real_snd_pcm_writei(p,buf,n);
}
int __real_snd_pcm_delay(snd_pcm_t *,snd_pcm_sframes_t *);
int __wrap_snd_pcm_delay(snd_pcm_t *p,snd_pcm_sframes_t *delay) {
    if (*injected==2) { ++*injected; return -EPIPE; }
    return __real_snd_pcm_delay(p,delay);
}

static void put(unsigned char *h,int offset,unsigned n) {
    memcpy(h+offset,&n,sizeof n);
}
int main(void) {
    char root[]="/tmp/rbd-pcm-XXXXXX";
    assert(mkdtemp(root) && !chdir(root) && !mkdir("notes",0700));
    int d=notes_dir();
    assert(d>=0);
    static const char conf[]="pcm.hdmi { @args [ CARD DEV ] @args.CARD { type string } "
        "@args.DEV { type integer } type null }\n";
    assert(!publish(d,"alsa.conf",conf,sizeof conf-1,1));
    assert(!setenv("ALSA_CONFIG_PATH","notes/alsa.conf",1));
    static unsigned char frame[RGB_BYTES],reply[RGB_BYTES],data[LIMIT];
    frame[0]=17; frame[RGB_BYTES-1]=88;
    assert(!publish(d,"Clip.rgb",frame,sizeof frame,1));
    assert(!publish(d,"Clip.wav","invalid",7,1));
    injected=mmap(NULL,sizeof *injected,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANONYMOUS,-1,0);
    assert(injected!=MAP_FAILED);
    win.win_id=APP_MEDIA;
    assert(!attach_service());
    for (int i=0;i<20;i++) {
        assert(rbd_fetch("play",4,data,sizeof data)<0);
        assert(rbd_frame(reply,sizeof reply)<0 && service>=0);
    }
    unsigned char wav[44+4*4800]="RIFF";
    memcpy(wav+8,"WAVEfmt ",8);
    memcpy(wav+36,"data",4);
    put(wav,4,sizeof wav-8); put(wav,16,16); put(wav,20,0x20001);
    put(wav,24,48000); put(wav,28,192000); put(wav,32,0x100004); put(wav,40,sizeof wav-44);
    assert(!publish(d,"Clip.wav",wav,sizeof wav,0));
    assert(!rbd_fetch("play",4,data,sizeof data));
    struct pollfd ready={tick,POLLIN,0};
    assert(poll(&ready,1,5000)==1);
    int pos=rbd_frame(reply,sizeof reply);
    assert(pos==10000 && !memcmp(reply,frame,sizeof frame));
    assert(!shutdown(service,SHUT_RDWR));
    assert(rbd_frame(reply,sizeof reply)<0 && service<0);
    close(tick);
    int status;
    assert(wait(&status)>0 && WIFEXITED(status) && !WEXITSTATUS(status));
    assert(*injected==3 && !munmap(injected,sizeof *injected));
    assert(!unlinkat(d,"Clip.wav",0) && !unlinkat(d,"Clip.rgb",0) && !unlinkat(d,"alsa.conf",0));
    close(d);
    assert(!rmdir("notes") && !chdir("/") && !rmdir(root));
}
