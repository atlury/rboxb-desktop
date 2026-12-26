#define _GNU_SOURCE
#include <sys/ioctl.h>
#include <assert.h>
static int revoke_once(int fd,unsigned long op,...);
#define ioctl revoke_once
#include "../platform/input.c"
static int revocations;
static int revoke_once(int fd,unsigned long op,...) {
    assert(fd>=0 && op==EVIOCREVOKE);
    if (++revocations==1) { errno=EINTR; return -1; }
    return 0;
}

static void expect_key(int fd,int value) {
    struct { unsigned marker,generation; RbdGameEvent e; } packet;
    assert(recv(fd,&packet,sizeof packet,MSG_TRUNC|MSG_DONTWAIT)==sizeof packet);
    RbdGameEvent expected={EV_KEY,KEY_W,value};
    assert(!packet.marker && packet.generation==18 && !memcmp(&packet.e,&expected,sizeof expected));
}

int main(void) {
    assert(seat_inherit()==-1 && !inherited);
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
    rbd_keymap(NO_REPEAT|FAST_POINTER|INVERT_WHEEL|RIGHT_HAND_BUTTON);
    EVENT(EV_KEY,KEY_X,2);
    EVENT(EV_KEY,BTN_LEFT,1);
    EVENT(EV_REL,REL_X,-12);
    EVENT(EV_KEY,BTN_RIGHT,1);
    EVENT(EV_REL,REL_WHEEL,1);
    EVENT(EV_SYN,SYN_REPORT,0);
    rbd_keymap(0);
    EVENT(EV_KEY,BTN_RIGHT,0);
    const char *changed[]={"pointer 775 350","down","key down","up"};
    for (int i=0;i<4;i++) {
        char buf[LINE]={0};
        assert(recv(f[1],buf,sizeof buf,MSG_DONTWAIT)==(ssize_t)strlen(changed[i]) && !strcmp(changed[i],buf));
    }
    rbd_grab(17);
    EVENT(EV_KEY,KEY_W,1);
    EVENT(EV_REL,REL_X,2500);
    EVENT(EV_REL,REL_Y,-1600);
    EVENT(EV_REL,REL_WHEEL,-2);
    EVENT(EV_SYN,SYN_REPORT,0);
    EVENT(EV_KEY,BTN_RIGHT,1);
    EVENT(EV_KEY,BTN_RIGHT,0);
    EVENT(EV_KEY,KEY_F12,1);
    const RbdGameEvent raw[]={{EV_KEY,KEY_W,1},{EV_REL,REL_X,2500},{EV_REL,REL_Y,-1600},
        {EV_REL,REL_WHEEL,-2},{EV_KEY,BTN_RIGHT,1},{EV_KEY,BTN_RIGHT,0}};
    for (unsigned i=0;i<sizeof raw/sizeof *raw;i++) {
        struct { unsigned marker,generation; RbdGameEvent e; } packet;
        assert(recv(f[1],&packet,sizeof packet,MSG_TRUNC|MSG_DONTWAIT)==sizeof packet);
        assert(!packet.marker && packet.generation==17 && !memcmp(&packet.e,raw+i,sizeof packet.e));
    }
    char cmd[8];
    assert(recv(f[1],cmd,sizeof cmd,MSG_DONTWAIT)==4 && !memcmp(cmd,"game",4));
    rbd_grab(0);
    EVENT(EV_KEY,KEY_W,2);
    EVENT(EV_KEY,KEY_W,0);
    assert(recv(f[1],cmd,sizeof cmd,MSG_DONTWAIT)<0 && errno==EAGAIN);
    // A lost report and managed suspension both release a held game key.
    rbd_grab(18);
    EVENT(EV_KEY,KEY_W,1);
    EVENT(EV_SYN,SYN_DROPPED,0);
    EVENT(EV_KEY,KEY_X,1);
    EVENT(EV_SYN,SYN_REPORT,0);
    expect_key(f[1],1); expect_key(f[1],0);
    assert(recv(f[1],cmd,sizeof cmd,MSG_DONTWAIT)==6 && !memcmp(cmd,"cancel",6));
    EVENT(EV_KEY,KEY_W,1);
    struct pollfd devices[DEVICES];
    struct device state[DEVICES]={0};
    state[0]=d;
    for (int i=0;i<DEVICES;i++) devices[i]=(struct pollfd){.fd=-1};
    int fd=devices[0].fd=dup(f[1]);
    managed=active=1;
    assert(fd>=0 && !suspend_inputs(devices,state) && !active && revocations==2);
    assert(devices[0].fd<0 && fcntl(fd,F_GETFD)<0 && errno==EBADF);
    expect_key(f[1],1); expect_key(f[1],0);
    assert(recv(f[1],cmd,sizeof cmd,MSG_DONTWAIT)==6 && !memcmp(cmd,"cancel",6));
    managed=0;
    rbd_grab(0);
    int stream[2];
    assert(!pipe(stream) && dup2(stream[0],0)==0);
    assert(write(stream[1],"tree\n",5)==5);
    close(stream[1]);
    rbd_seat(f[0],0,800,600);
    rbd_read_input(NULL);
    char buf[LINE]={0};
    assert(recv(f[1],buf,sizeof buf,MSG_DONTWAIT)==4 && !strcmp(buf,"tree"));
}
