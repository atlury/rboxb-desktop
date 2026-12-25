#include "../platform/input.c"
#include <assert.h>

int main(void) {
    int f[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,f));
    rbd_seat(f[0],1,800,600);
    struct device d={0};
#define EVENT(t,c,v) assert(!translate(&d,(struct input_event){.type=t,.code=c,.value=v}))
    EVENT(EV_KEY,KEY_LEFTSHIFT,1);
    EVENT(EV_KEY,KEY_A,1);
    EVENT(EV_REL,REL_X,-500);
    EVENT(EV_REL,REL_Y,50);
    EVENT(EV_KEY,BTN_LEFT,1);
    EVENT(EV_SYN,SYN_DROPPED,0);
    EVENT(EV_KEY,KEY_X,1);
    EVENT(EV_SYN,SYN_REPORT,0);
    EVENT(EV_KEY,KEY_X,1);
    rbd_keymap(1);
    EVENT(EV_KEY,KEY_Y,1);
    EVENT(EV_KEY,KEY_RIGHTALT,1);
    EVENT(EV_KEY,KEY_LEFT,1);
    EVENT(EV_KEY,KEY_2,1);
    EVENT(EV_KEY,KEY_LEFTSHIFT,1);
    EVENT(EV_KEY,KEY_4,1);
    EVENT(EV_KEY,KEY_LEFTSHIFT,0);
    EVENT(EV_KEY,KEY_RIGHTALT,0);
    EVENT(EV_KEY,KEY_F2,1);
    EVENT(EV_KEY,KEY_F3,1);
    EVENT(EV_KEY,KEY_PAGEDOWN,1);
    EVENT(EV_KEY,KEY_HOME,1);
    EVENT(EV_KEY,KEY_LEFTCTRL,1);
    EVENT(EV_KEY,KEY_Y,1);
    EVENT(EV_KEY,KEY_LEFTCTRL,0);
    EVENT(EV_KEY,KEY_LEFTSHIFT,1);
    EVENT(EV_KEY,KEY_RIGHTSHIFT,1);
    EVENT(EV_KEY,KEY_LEFTSHIFT,0);
    EVENT(EV_KEY,KEY_A,1);
    EVENT(EV_REL,REL_X,900);
    EVENT(EV_REL,REL_WHEEL,-1);
    EVENT(EV_SYN,SYN_REPORT,0);
    const char *want[]={"key A","pointer 0 350","down","cancel","key x","key z","snap l",
                        "workspace 2","send 4","deskbar","tray","next","key home","undo","key A","pointer 799 350","key down"};
    for (unsigned i=0;i<sizeof want/sizeof *want;i++) {
        char buf[LINE]={0};
        assert(recv(f[1],buf,sizeof buf,MSG_DONTWAIT)==(ssize_t)strlen(want[i]));
        assert(!strcmp(buf,want[i]));
    }
    int stream[2];
    assert(!pipe(stream) && dup2(stream[0],0)==0);
    assert(write(stream[1],"tree\n",5)==5);
    close(stream[1]);
    rbd_seat(f[0],0,800,600);
    rbd_read_input(NULL);
    char buf[LINE]={0};
    assert(recv(f[1],buf,sizeof buf,MSG_DONTWAIT)==4 && !strcmp(buf,"tree"));
}
