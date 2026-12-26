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
#include <stdlib.h>
#include <sys/un.h>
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

static int inherited,managed,active,input_dir=-1;
static int mailbox(const void *data,size_t n) {
    // A managed seat must always be able to revoke devices. Other seats
    // can use the bounded send timeout set by the session.
    int flags=MSG_NOSIGNAL|(managed?MSG_DONTWAIT:0);
    return TEMP_FAILURE_RETRY(send(seat.fd,data,n,flags))==(ssize_t)n?0:-1;
}

static int emit(const char *cmd) {
    return mailbox(cmd,strlen(cmd));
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
    return mailbox(&packet,sizeof packet);
}

static int release_keys(const struct device *d) {
    unsigned g=d->generation;
    if (g && g==atomic_load(&grab)) for (int k=0;k<=KEY_MAX;k++)
        if ((d->held[k>>3]&(1U<<(k&7))) && game_event(g,EV_KEY,k,0)) return -1;
    return 0;
}

static int translate(struct device *d,struct input_event e) {
    unsigned g=atomic_load(&grab);
    if (g!=d->generation) {
        if (g) memset(d->held,0,sizeof d->held);
        d->generation=g;
        d->primary=d->dx=d->dy=d->wheel=d->ctrl=d->alt=d->shift=0;
    }
    if (e.type==EV_SYN && e.code==SYN_DROPPED) {
        if (release_keys(d)) return -1;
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

// Physical seats consume the exact inherited snapshot. Only an explicitly
// managed seat can open eventN relative to the launcher's pinned directory.
enum { CONTROL=4, INPUT_DIR=9, SWITCH=DEVICES+2 };
static unsigned granted;

static int directory_ok(void) {
    struct stat st;
    return !fstat(INPUT_DIR,&st) && S_ISDIR(st.st_mode) && !st.st_uid &&
           !(st.st_mode&022) && st.st_nlink;
}

static int controller_ok(void) {
    struct sockaddr_un addr;
    int type;
    socklen_t n=sizeof addr, len=sizeof type;
    if (getpeername(CONTROL,(struct sockaddr *)&addr,&n) || addr.sun_family!=AF_UNIX ||
        n!=offsetof(struct sockaddr_un,sun_path)) return 0;
    n=sizeof addr;
    return !getsockname(CONTROL,(struct sockaddr *)&addr,&n) && n==offsetof(struct sockaddr_un,sun_path) &&
           !getsockopt(CONTROL,SOL_SOCKET,SO_TYPE,&type,&len) && type==SOCK_SEQPACKET;
}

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
    const char *mode=getenv("RBD_MANAGED_SEAT");
    if (mode) {
        if (strcmp(mode,"1") || mask || !controller_ok() || !directory_ok() ||
            fcntl(CONTROL,F_SETFD,FD_CLOEXEC) || fcntl(INPUT_DIR,F_SETFD,FD_CLOEXEC)) return -1;
        managed=1; input_dir=INPUT_DIR;
    }
    granted=mask;
    inherited=1;
    return 0;
}

static int keys(int fd) {
    unsigned long types=0;
    return ioctl(fd,EVIOCGBIT(0,sizeof types),&types)>=0 && (types&(1UL<<EV_KEY));
}

static void devices(struct pollfd *f) {
    if (managed) return;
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
        if (!keys(fd)) {
            close(fd);
            continue;
        }
        f[i]=(struct pollfd){fd,POLLIN,0};
    }
}

static int drop_input(struct pollfd *f,struct device *d) {
    int failed=0;
    if (f->fd>=0) {
        if (managed && TEMP_FAILURE_RETRY(ioctl(f->fd,EVIOCREVOKE,0UL))<0 && errno!=ENODEV) failed=1;
        if (close(f->fd)) failed=1;
    }
    if (release_keys(d)) failed=1;
    *f=(struct pollfd){.fd=-1};
    *d=(struct device){0};
    return failed;
}

static int suspend_inputs(struct pollfd *f,struct device *d) {
    int failed=0;
    active=0;
    for (int i=0;i<DEVICES;i++) failed|=drop_input(f+i,d+i);
    return emit("cancel") || failed;
}

static int same_node(const struct stat *a,const struct stat *b) {
    return S_ISCHR(b->st_mode) && a->st_dev==b->st_dev && a->st_ino==b->st_ino && a->st_rdev==b->st_rdev;
}

// Reconcile hotplug, replacement and access loss on each directory change.
// Check both sides of openat so the session accepts only the intended device.
static int refresh(struct pollfd *f,struct device *d) {
    if (!directory_ok()) return -1;
    for (int i=0;i<DEVICES;i++) {
        char name[16];
        snprintf(name,sizeof name,"event%d",i);
        struct stat node,opened;
        int present=!fstatat(input_dir,name,&node,AT_SYMLINK_NOFOLLOW) &&
            S_ISCHR(node.st_mode) && node.st_rdev==makedev(13,64+i) &&
            !faccessat(input_dir,name,R_OK,AT_SYMLINK_NOFOLLOW);
        if (f[i].fd>=0) {
            if (present && !fstat(f[i].fd,&opened) && same_node(&node,&opened)) continue;
            if (drop_input(f+i,d+i) || emit("cancel")) return -1;
        }
        if (!present) continue;
        int fd=openat(input_dir,name,O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW|O_NOCTTY);
        if (fd<0) continue;
        if (fstat(fd,&opened) || !same_node(&node,&opened) || !keys(fd)) { close(fd); continue; }
        f[i]=(struct pollfd){fd,POLLIN,0};
    }
    return 0;
}

// Echo the operation and its eight-byte nonce only after the transition.
// A release closes the directory permanently, even if sending the reply fails.
static int switch_inputs(struct pollfd *f,struct device *d) {
    uint8_t packet[9];
    if (TEMP_FAILURE_RETRY(recv(CONTROL,packet,sizeof packet,MSG_TRUNC|MSG_DONTWAIT))!=sizeof packet) return -1;
    int op=packet[0];
    if (op=='A') {
        if (refresh(f,d)) return -1;
        active=1;
    } else if (op=='S' || op=='R') {
        if (suspend_inputs(f,d)) return -1;
    } else return -1;
    if (op=='R') {
        input_dir=-1;
        if (close(INPUT_DIR)) return -1;
    }
    if (TEMP_FAILURE_RETRY(send(CONTROL,packet,sizeof packet,MSG_DONTWAIT|MSG_NOSIGNAL))!=sizeof packet) return -1;
    return op=='R';
}

// Watch the pinned directory, never a later replacement of /dev/input.
// Losing notification coverage invalidates the grant.
static int change_batch(int fd) {
    char buf[4096];
    ssize_t n=TEMP_FAILURE_RETRY(read(fd,buf,sizeof buf));
    if (n<=0) return -1;
    for (size_t i=0;i<(size_t)n;) {
        struct inotify_event e;
        if ((size_t)n-i<sizeof e) return -1;
        memcpy(&e,buf+i,sizeof e);
        i+=sizeof e;
        if (e.len>(size_t)n-i ||
            (e.mask&(IN_IGNORED|IN_UNMOUNT|IN_Q_OVERFLOW|IN_MOVE_SELF|IN_DELETE_SELF))) return -1;
        i+=e.len;
    }
    return 0;
}

void rbd_seat(int fd,int enable,int w,int h) {
    seat=(struct seat){fd,enable,w/2,h/2,w,h};
}

void *rbd_read_input(void *unused) {
    (void)unused;
    prctl(PR_SET_NAME,"rbd-input");
    struct device state[DEVICES]={0};
    struct pollfd f[SWITCH+1]={{0,POLLIN,0},{-1,POLLIN,0}};
    for (int i=2;i<=SWITCH;i++) f[i].fd=-1;
    if (seat.keyboard) {
        if (managed) f[SWITCH]=(struct pollfd){CONTROL,POLLIN,0};
        if (!inherited || managed) {
            const char *path=managed?"/proc/self/fd/9":"/dev/input";
            uint32_t mask=IN_CREATE|IN_ATTRIB|IN_MOVED_TO|IN_ONLYDIR;
            if (managed) mask|=IN_DELETE|IN_MOVED_FROM|IN_DELETE_SELF|IN_MOVE_SELF;
            f[1].fd=inotify_init1(IN_NONBLOCK|IN_CLOEXEC);
            if (f[1].fd<0 || inotify_add_watch(f[1].fd,path,mask)<0) {
                if (managed) goto stop;
                if (f[1].fd>=0) close(f[1].fd);
                f[1].fd=-1;
            }
        }
        devices(f+2);
    }
    char line[LINE+1],chunk[512];
    unsigned used=0;
    for (;;) {
        if (poll(f,SWITCH+1,-1)<0) { if (errno==EINTR) continue; break; }
        // Handle revocations before reading from any previously polled device.
        if (f[SWITCH].revents) {
            int result=f[SWITCH].revents==POLLIN?switch_inputs(f+2,state):-1;
            if (result<0) break;
            if (result>0) {
                close(CONTROL); f[SWITCH].fd=-1;
                close(f[1].fd); f[1].fd=-1;
            }
            continue;
        }
        if (managed && f[1].revents) {
            if (f[1].revents!=POLLIN || change_batch(f[1].fd) || (active && refresh(f+2,state))) break;
            continue;
        }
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
                if (drop_input(f+i+2,state+i) || emit("cancel")) goto stop;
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
    if (managed && f[SWITCH].fd>=0) {
        (void)suspend_inputs(f+2,state);
        if (input_dir>=0) close(input_dir);
    }
    for (int i=1;i<=SWITCH;i++) if (f[i].fd>=0) close(f[i].fd);
    close(seat.fd);
    return NULL;
}
