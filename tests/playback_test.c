// Run unprivileged in an isolated guest with rbd-audio beside this test.
// The guest ALSA default must be a null sink.
#include "../platform/panel.c"
#include <assert.h>

static void put(unsigned char *h,int offset,unsigned n) {
    memcpy(h+offset,&n,sizeof n);
}
int main(void) {
    char root[]="/tmp/rbd-pcm-XXXXXX";
    assert(mkdtemp(root) && !chdir(root) && !mkdir("notes",0700));
    int d=notes_dir();
    assert(d>=0);
    static unsigned char frame[RGB_BYTES],reply[RGB_BYTES],data[LIMIT];
    frame[0]=17; frame[RGB_BYTES-1]=88;
    assert(!publish(d,"Clip.rgb",frame,sizeof frame,1));
    assert(!publish(d,"Clip.wav","invalid",7,1));
    win.win_id=APP_MEDIA;
    assert(!attach_service());
    assert(rbd_fetch("audio",5,data,sizeof data)==2 && data[0]==10 && !data[1]);
    assert(rbd_fetch("output",6,data,sizeof data)==2 && data[1]==1);
    assert(rbd_fetch("output",6,data,sizeof data)==2 && data[1]==2);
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
    assert(!unlinkat(d,"Clip.wav",0) && !unlinkat(d,"Clip.rgb",0));
    close(d);
    assert(!rmdir("notes") && !chdir("/") && !rmdir(root));
}
