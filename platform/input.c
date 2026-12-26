// Translate complete evdev reports and the local operator stream into one ordered mailbox.
#define _GNU_SOURCE
#include "session.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include "client-abi/rbd_client.h"
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/socket.h>
#include <unistd.h>

enum { LINE=96, DEVICES=SEAT_DEVICES };
struct device {
    int shift,alt,ctrl,skip,dx,dy,wheel,primary;
    unsigned generation;
    uint8_t held[KEY_MAX/8+1];
};
struct seat { int fd, keyboard, x,y,w,h; };
static struct seat seat;
#include <stdatomic.h>
static atomic_uint grab;
void rbd_grab(unsigned generation) { atomic_store(&grab,generation); }
enum { SWAP_YZ=1, NO_REPEAT=2, RIGHT_HAND_BUTTON=4, INVERT_WHEEL=8, FAST_POINTER=16 };
static atomic_int layout;
void rbd_keymap(int settings) { atomic_store(&layout,settings); }

static int emit(const char *cmd) {
    size_t n=strlen(cmd);
    // Backpressure is local to the input mailbox, never a client IPC wait.
    return TEMP_FAILURE_RETRY(send(seat.fd,cmd,n,MSG_NOSIGNAL))==(ssize_t)n?0:-1;
}

static int key(struct device *d,int code,int value) {
    int *mod=code==KEY_LEFTSHIFT || code==KEY_RIGHTSHIFT?&d->shift:
             code==KEY_LEFTALT || code==KEY_RIGHTALT?&d->alt:
             code==KEY_LEFTCTRL || code==KEY_RIGHTCTRL?&d->ctrl:NULL;
    if (mod) {
        int bit=code==KEY_LEFTSHIFT || code==KEY_LEFTALT || code==KEY_LEFTCTRL?1:2;
        *mod=value?*mod|bit:*mod&~bit;
        return 0;
    }
    int settings=atomic_load(&layout);
    if (code==BTN_LEFT || code==BTN_RIGHT) {
        if (value==1 && !d->primary && code==((settings&RIGHT_HAND_BUTTON)?BTN_RIGHT:BTN_LEFT)) {
            d->primary=code;
            return emit("down");
        }
        if (!value && d->primary==code) { d->primary=0; return emit("up"); }
        return 0;
    }
    if (value==2 && (settings&NO_REPEAT)) return 0;
    if (!value) return 0;
    if (d->alt) {
        if (value!=1) return 0;
        if (code>=KEY_1 && code<=KEY_4) {
            char cmd[16];
            snprintf(cmd,sizeof cmd,"%s %d",d->shift?"send":"workspace",1+code-KEY_1);
            return emit(cmd);
        }
        switch (code) {
        case KEY_TAB: return emit("alttab");
        case KEY_F4: return emit("close");
        case KEY_LEFT: return emit("snap l");
        case KEY_RIGHT: return emit("snap r");
        case KEY_UP: return emit("max");
        case KEY_DOWN: return emit("min");
        }
        return 0;
    }
    if (d->ctrl) {
        if (value!=1) return 0;
        if (code==KEY_S) return emit("save");
        return code==((settings&SWAP_YZ)?KEY_Y:KEY_Z)?emit("undo"):0;
    }
    switch (code) {
    case KEY_F3: return value==1?emit("tray"):0;
    case KEY_F2: return value==1?emit("deskbar"):0;
    case KEY_HOME: return emit("key home");
    case KEY_END: return emit("key end");
    case KEY_PAGEUP: return emit("previous");
    case KEY_PAGEDOWN: return emit("next");
    case KEY_F1: return value==1?emit("palette"):0;
    case KEY_BACKSPACE: return emit("key backspace");
    case KEY_LEFT: return emit("key left");
    case KEY_RIGHT: return emit("key right");
    case KEY_UP: return emit("key up");
    case KEY_DOWN: return emit("key down");
    case KEY_ENTER: case KEY_KPENTER: return emit("key enter");
    case KEY_ESC: return emit("key esc");
    case KEY_SPACE: return emit("key space");
    }
    static const char base[]="  1234567890-=  qwertyuiop[]  asdfghjkl;'` \\zxcvbnm,./";
    static const char shift[]="  !@#$%^&*()_+  QWERTYUIOP{}  ASDFGHJKL:\"~ |ZXCVBNM<>?";
    if ((unsigned)code>=sizeof base-1 || base[code]==' ') return 0;
    char cmd[]="key ?";
    if (settings&SWAP_YZ) {
        if (code==KEY_Y) code=KEY_Z;
        else if (code==KEY_Z) code=KEY_Y;
    }
    cmd[4]=d->shift?shift[code]:base[code];
    return emit(cmd);
}

static int clamp(int n,int end) { return n<0?0:n>=end?end-1:n; }
static int motion(struct device *d) {
    if (!d->dx && !d->dy) return 0;
    int scale=(atomic_load(&layout)&FAST_POINTER)?2:1;
    seat.x=clamp(seat.x+scale*d->dx,seat.w);
    seat.y=clamp(seat.y+scale*d->dy,seat.h);
    d->dx=d->dy=0;
    char line[40];
    snprintf(line,sizeof line,"pointer %d %d",seat.x,seat.y);
    return emit(line);
}

static int game_event(unsigned generation,unsigned type,unsigned code,int value) {
    struct { unsigned marker,generation; RbdGameEvent e; } packet={0,generation,{type,code,value}};
    return TEMP_FAILURE_RETRY(send(seat.fd,&packet,sizeof packet,MSG_NOSIGNAL))==sizeof packet?0:-1;
}

static int translate(struct device *d,struct input_event e) {
    unsigned g=atomic_load(&grab);
    if (g!=d->generation) {
        d->generation=g;
        d->primary=d->dx=d->dy=d->wheel=d->ctrl=d->alt=d->shift=0;
    }
    if (e.type==EV_SYN && e.code==SYN_DROPPED) {
        *d=(struct device){.skip=1};
        return emit("cancel");
    }
    if (!d->skip && e.type==EV_KEY && e.code==KEY_F12) return e.value==1?emit("game"):0;
    if (!d->skip && e.type==EV_KEY && e.code<=KEY_MAX && e.value>=0 && e.value<=2) {
        uint8_t *held=&d->held[e.code>>3],bit=1U<<(e.code&7);
        int was=*held&bit;
        if (!e.value) *held&=~bit;
        if (g) {
            if (e.value) *held|=bit;
            return game_event(g,e.type,e.code,e.value);
        }
        if (was) return 0;
    }
    if (e.type==EV_SYN && e.code==SYN_REPORT) {
        if (g) {
            int x=d->dx,y=d->dy,w=d->wheel;
            d->dx=d->dy=d->wheel=d->skip=0;
            return (x && game_event(g,EV_REL,REL_X,x)) || (y && game_event(g,EV_REL,REL_Y,y)) ||
                   (w && game_event(g,EV_REL,REL_WHEEL,w)) ? -1:0;
        }
        int wheel=(atomic_load(&layout)&INVERT_WHEEL)?-d->wheel:d->wheel;
        d->skip=d->wheel=0;
        if (motion(d)) return -1;
        return wheel?emit(wheel>0?"key up":"key down"):0;
    }
    if (d->skip) return 0;
    if (e.type==EV_KEY) {
        if (g) return 0;
        if ((e.code==BTN_LEFT || e.code==BTN_RIGHT) && motion(d)) return -1;
        return key(d,e.code,e.value);
    }
    if (e.type==EV_REL && e.value>=-32768 && e.value<=32767) {
        if (e.code==REL_X) d->dx=clamp(d->dx+e.value+32768,65536)-32768;
        if (e.code==REL_Y) d->dy=clamp(d->dy+e.value+32768,65536)-32768;
        if (e.code==REL_WHEEL) d->wheel=clamp(d->wheel+e.value+32768,65536)-32768;
    }
    return 0;
}

// Snapshot the granted slots before opening any session descriptors. A missing
// input is allowed. Never reopen a device by path on a delegated seat.
static int inherited;
static unsigned granted;
int seat_inherit(void) {
    unsigned mask=0;
    for (int i=-1;i<DEVICES;i++) {
        int fd=SEAT_INPUT+i;
        struct stat st;
        if (fstat(fd,&st)) {
            if (i>=0 && errno==EBADF) continue;
            return -1;
        }
        int flags=fcntl(fd,F_GETFL);
        if (!S_ISCHR(st.st_mode) || st.st_rdev!=(i<0?makedev(226,0):makedev(13,64+i)) ||
            flags<0 || (flags&O_ACCMODE)!=(i<0?O_RDWR:O_RDONLY) ||
            (i>=0 && !(flags&O_NONBLOCK)) || fcntl(fd,F_SETFD,FD_CLOEXEC)) return -1;
        if (i>=0) mask|=1u<<i;
    }
    granted=mask;
    inherited=1;
    return 0;
}

static void devices(struct pollfd *f) {
    for (int i=0;i<DEVICES;i++) if (f[i].fd<0) {
        char path[40];
        int fd;
        if (inherited) {
            if (!(granted&(1u<<i))) continue;
            granted&=~(1u<<i);
            fd=SEAT_INPUT+i;
        } else {
            snprintf(path,sizeof path,"/dev/input/event%d",i);
            fd=open(path,O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
        }
        if (fd<0) continue;
        unsigned long types=0;
        if (ioctl(fd,EVIOCGBIT(0,sizeof types),&types)<0 || !(types&(1UL<<EV_KEY))) {
            close(fd);
            continue;
        }
        f[i]=(struct pollfd){fd,POLLIN,0};
    }
}

void rbd_seat(int fd,int enable,int w,int h) {
    seat=(struct seat){fd,enable,w/2,h/2,w,h};
}

void *rbd_read_input(void *unused) {
    (void)unused;
    prctl(PR_SET_NAME,"rbd-input");
    struct device state[DEVICES]={0};
    struct pollfd f[DEVICES+2]={{0,POLLIN,0},{-1,POLLIN,0}};
    for (int i=2;i<DEVICES+2;i++) f[i].fd=-1;
    if (seat.keyboard) {
        if (!inherited) f[1].fd=inotify_init1(IN_NONBLOCK|IN_CLOEXEC);
        if (f[1].fd>=0 && inotify_add_watch(f[1].fd,"/dev/input",IN_CREATE|IN_ATTRIB|IN_MOVED_TO)<0) {
            close(f[1].fd); f[1].fd=-1;
        }
        devices(f+2);
    }
    char line[LINE+1],chunk[512];
    unsigned used=0;
    for (;;) {
        if (poll(f,DEVICES+2,-1)<0) { if (errno==EINTR) continue; break; }
        if (f[0].revents) {
            ssize_t n=TEMP_FAILURE_RETRY(read(0,chunk,sizeof chunk));
            if (!n || (n<0 && errno!=EAGAIN)) break;
            for (ssize_t i=0;i<n;i++) {
                unsigned char ch=chunk[i];
                if (ch=='\n') {
                    if (used && used<=LINE) { line[used]=0; if (emit(line)) goto stop; }
                    used=0;
                } else if (ch<32 || ch>126 || used>=LINE) used=LINE+1;
                else line[used++]=ch;
            }
        }
        for (int i=0;i<DEVICES;i++) if (f[i+2].revents) {
            struct input_event e[32];
            ssize_t n=read(f[i+2].fd,e,sizeof e);
            if (n<0 && (errno==EAGAIN || errno==EINTR)) continue;
            if (n<=0 || n%sizeof *e) {
                close(f[i+2].fd); f[i+2].fd=-1; state[i]=(struct device){0};
                if (emit("cancel")) goto stop;
                devices(f+2);
                continue;
            }
            for (size_t j=0;j<(size_t)n/sizeof *e;j++) if (translate(state+i,e[j])) goto stop;
        }
        if (f[1].revents) {
            ssize_t n=TEMP_FAILURE_RETRY(read(f[1].fd,chunk,sizeof chunk));
            if (n>0) devices(f+2);
            if ((f[1].revents&(POLLERR|POLLHUP|POLLNVAL)) || !n || (n<0 && errno!=EAGAIN)) {
                close(f[1].fd); f[1].fd=-1;
            }
        }
    }
stop:
    for (int i=1;i<DEVICES+2;i++) if (f[i].fd>=0) close(f[i].fd);
    close(seat.fd);
    return NULL;
}
