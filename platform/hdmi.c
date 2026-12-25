// Single HDMI output. Render and present at the preferred progressive mode.
#define _GNU_SOURCE
#include "client-abi/rbd_scene.h"
#include <signal.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <time.h>

#include <pthread.h>
#include <sys/resource.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <poll.h>
#include <unistd.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <linux/rtnetlink.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>

static unsigned W,H;
static int card;
static uint32_t connector, crtc, plane, fb_prop, format;
static drmModeModeInfo mode;
static int linkfd=-1, headless;
struct page { uint32_t fb, pitch; uint8_t *data; };
static struct page pages[2];
static unsigned flips;
static int64_t until;
static int64_t millis(void);

static void fail(const char *where) {
    perror(where);
    exit(1); // closing the DRM file retires its GEM handles and framebuffer IDs
}

static uint32_t property(uint32_t obj,uint32_t type,const char *name,uint64_t *val) {
    drmModeObjectProperties *list=drmModeObjectGetProperties(card,obj,type);
    if (!list) fail("properties");
    uint32_t id=0;
    for (unsigned j=0;j<list->count_props && !id;j++) {
        drmModePropertyRes *p=drmModeGetProperty(card,list->props[j]);
        if (!p) fail("property");
        if (!strcmp(name,p->name)) { id=p->prop_id; if (val) *val=list->prop_values[j]; }
        drmModeFreeProperty(p);
    }
    drmModeFreeObjectProperties(list);
    if (!id) { errno=ENOENT; fail(name); }
    return id;
}

static void discover(void) {
    card=open("/dev/dri/card0",O_RDWR|O_CLOEXEC);
    if (card<0 || drmSetClientCap(card,DRM_CLIENT_CAP_ATOMIC,1)) fail("atomic KMS");
    drmModeRes *r=drmModeGetResources(card);
    if (!r) fail("resources");
    uint32_t mask=0;
    for (int i=0;i<r->count_connectors && !connector;i++) {
        drmModeConnector *c=drmModeGetConnector(card,r->connectors[i]);
        if (!c) continue;
        if (c->connector_type==DRM_MODE_CONNECTOR_HDMIA && c->connection==DRM_MODE_CONNECTED) {
            for (int j=0;j<c->count_modes;j++) {
                drmModeModeInfo m=c->modes[j];
                if ((m.flags&DRM_MODE_FLAG_INTERLACE) || m.hdisplay<800 || m.vdisplay<600 ||
                    m.hdisplay>2560 || m.vdisplay>1600) continue;
                int pref=!!(m.type&DRM_MODE_TYPE_PREFERRED),old=!!(mode.type&DRM_MODE_TYPE_PREFERRED);
                if (!connector || pref>old ||
                    (pref==old && m.hdisplay*m.vdisplay>mode.hdisplay*mode.vdisplay) ||
                    (pref==old && m.hdisplay==mode.hdisplay && m.vdisplay==mode.vdisplay && m.vrefresh>mode.vrefresh)) {
                    mode=m; connector=c->connector_id;
                }
            }
            for (int j=0;j<c->count_encoders;j++) {
                drmModeEncoder *e=drmModeGetEncoder(card,c->encoders[j]);
                if (e) { mask|=e->possible_crtcs; drmModeFreeEncoder(e); }
            }
        }
        drmModeFreeConnector(c);
        if (!connector) mask=0;
    }
    drmModePlaneRes *list=drmModeGetPlaneResources(card);
    if (!list) fail("planes");
    for (int i=0;i<r->count_crtcs && i<32 && !plane;i++) {
        if (!(mask&(1u<<i))) continue;
        for (unsigned j=0;j<list->count_planes && !plane;j++) {
            uint64_t type;
            drmModePlane *p=drmModeGetPlane(card,list->planes[j]);
            if (!p) continue;
            property(p->plane_id,DRM_MODE_OBJECT_PLANE,"type",&type);
            if (type==DRM_PLANE_TYPE_PRIMARY && (p->possible_crtcs&(1u<<i))) {
                for (unsigned k=0;k<p->count_formats;k++) {
                    if (p->formats[k]==DRM_FORMAT_XBGR8888) { format=p->formats[k]; break; }
                    if (p->formats[k]==DRM_FORMAT_XRGB8888) format=p->formats[k];
                }
                if (format) { plane=p->plane_id; crtc=r->crtcs[i]; }
            }
            drmModeFreePlane(p);
        }
    }
    drmModeFreePlaneResources(list);
    drmModeFreeResources(r);
    if (!connector || !plane) { errno=ENODEV; fail("HDMI primary plane"); }
    W=mode.hdisplay; H=mode.vdisplay;
    fb_prop=property(plane,DRM_MODE_OBJECT_PLANE,"FB_ID",NULL);
    printf("HDMI %ux%u connector=%u crtc=%u plane=%u format=%.4s master=%d\n",
        mode.hdisplay,mode.vdisplay,connector,crtc,plane,(char *)&format,drmIsMaster(card));
}

static void allocate(struct page *p) {
    uint32_t handles[4]={0}, pitches[4]={0}, offsets[4]={0};
    uint64_t bytes,offset;
    if (drmModeCreateDumbBuffer(card,W,H,32,0,handles,pitches,&bytes) ||
        pitches[0]<4*W || bytes<(uint64_t)pitches[0]*H ||
        drmModeAddFB2(card,W,H,format,handles,pitches,offsets,&p->fb,0) ||
        drmModeMapDumbBuffer(card,handles[0],&offset)) fail("scanout buffer");
    p->pitch=pitches[0];
    p->data=mmap(NULL,bytes,PROT_WRITE,MAP_SHARED,card,offset);
    if (p->data==MAP_FAILED) fail("map");
}

static void add(drmModeAtomicReq *req,uint32_t obj,uint32_t type,const char *name,uint64_t value) {
    uint32_t id=property(obj,type,name,NULL);
    if (drmModeAtomicAddProperty(req,obj,id,value)<0) fail(name);
}

static void flipped(int fd,unsigned seq,unsigned sec,unsigned usec,void *unused) {
    (void)fd; (void)unused;
    if (flips<8) printf("flip=%u sequence=%u time=%u.%06u\n",flips+1,seq,sec,usec);
    flips++;
    until=0;
}

struct area { unsigned x,y,r,b; };
static void present(const uint8_t *rgba, struct area d) {
    // Each back buffer is two commits old. Restore both generations of damage.
    static struct area last;
    struct area a=d;
    if (flips) {
        if (last.x<a.x) a.x=last.x;
        if (last.y<a.y) a.y=last.y;
        if (last.r>a.r) a.r=last.r;
        if (last.b>a.b) a.b=last.b;
    }
    last=d;
    struct page *p=&pages[flips&1];
    for (unsigned y=a.y;y<a.b;y++) {
        uint8_t *row=p->data+(size_t)y*p->pitch;
        if (format==DRM_FORMAT_XBGR8888) memcpy(row+4*a.x,rgba+4*(W*y+a.x),4*(a.r-a.x));
        else for (unsigned x=4*a.x;x<4*a.r;x+=4) {
            const uint8_t *b=rgba+4*W*y+x;
            ((uint32_t *)row)[x/4]=(b[0]<<16)|(b[1]<<8)|b[2];
        }
    }
    drmModeAtomicReq *req=drmModeAtomicAlloc();
    if (!req || drmModeAtomicAddProperty(req,plane,fb_prop,p->fb)<0) fail("framebuffer");
    uint32_t flags=0,blob=0;
    if (!flips) {
        if (drmModeCreatePropertyBlob(card,&mode,sizeof mode,&blob)) fail("mode blob");
        add(req,connector,DRM_MODE_OBJECT_CONNECTOR,"CRTC_ID",crtc);
        add(req,crtc,DRM_MODE_OBJECT_CRTC,"ACTIVE",1);
        add(req,crtc,DRM_MODE_OBJECT_CRTC,"MODE_ID",blob);
        add(req,plane,DRM_MODE_OBJECT_PLANE,"CRTC_ID",crtc);
        add(req,plane,DRM_MODE_OBJECT_PLANE,"SRC_X",0);
        add(req,plane,DRM_MODE_OBJECT_PLANE,"SRC_Y",0);
        add(req,plane,DRM_MODE_OBJECT_PLANE,"SRC_W",W<<16);
        add(req,plane,DRM_MODE_OBJECT_PLANE,"SRC_H",H<<16);
        add(req,plane,DRM_MODE_OBJECT_PLANE,"CRTC_X",0);
        add(req,plane,DRM_MODE_OBJECT_PLANE,"CRTC_Y",0);
        add(req,plane,DRM_MODE_OBJECT_PLANE,"CRTC_W",W);
        add(req,plane,DRM_MODE_OBJECT_PLANE,"CRTC_H",H);
        flags=DRM_MODE_ATOMIC_ALLOW_MODESET;
        if (drmModeAtomicCommit(card,req,flags|DRM_MODE_ATOMIC_TEST_ONLY,NULL)) fail("test modeset");
        printf("validated native %ux%u @ %u\n",W,H,mode.vrefresh);
    }
    if (drmModeAtomicCommit(card,req,flags|DRM_MODE_ATOMIC_NONBLOCK|DRM_MODE_PAGE_FLIP_EVENT,NULL))
        fail("commit");
    drmModeAtomicFree(req);
    if (blob) drmModeDestroyPropertyBlob(card,blob);
    until=millis()+2000;
}

// Subscribe before checking carrier so disconnect cannot race the initial sample.
static int link_watch(void) {
    int fd=socket(AF_NETLINK,SOCK_RAW|SOCK_CLOEXEC,NETLINK_ROUTE);
    struct sockaddr_nl a={.nl_family=AF_NETLINK,.nl_groups=RTMGRP_LINK};
    if (fd<0 || bind(fd,(struct sockaddr *)&a,sizeof a)) fail("link events");
    return fd;
}

static int connected(void) {
    char c;
    int f=open("/sys/class/net/usb0/carrier",O_RDONLY|O_CLOEXEC);
    if (f<0) return 0;
    int up=read(f,&c,1)==1 && c=='1';
    close(f);
    return up;
}

// Each slot has a new private socket, surface pair and pidfd on every launch.
// The renderer never sees the display, control FIFO, or another client's buffers.
enum { CLIENTS=4, COMMIT=100, LOST=110, LINE=96 };
struct client {
    RbdPanel panel;
    uint8_t *front;
    int pidfd, x, y;
    int64_t deadline;
};
static struct client clients[CLIENTS+1];

static int64_t millis(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec*1000LL+ts.tv_nsec/1000000;
}

// A blocked client or flip cannot stop input collection. Commands are discrete
// packets. A full mailbox cancels the input stream instead of dropping a keystroke.
static int queue[2];

static void *input_loop(void *unused) {
    (void)unused;
    prctl(PR_SET_NAME,"rbd-input");
    uint8_t line[LINE],chunk[256];
    unsigned used=0;
    for (;;) {
        ssize_t n=read(0,chunk,sizeof chunk);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) break;
        for (ssize_t i=0;i<n;i++) {
            uint8_t ch=chunk[i];
            if (ch=='\n') {
                if (used && used<=LINE &&
                    send(queue[1],line,used,MSG_DONTWAIT|MSG_NOSIGNAL)!=used) goto stop;
                used=0;
            } else if (ch<32 || ch>126 || used>=LINE) used=LINE+1;
            else line[used++]=ch;
        }
    }
stop:
    close(queue[1]);
    return NULL;
}

int rbd_start(int action) {
    setvbuf(stdout,NULL,_IONBF,0);
    if (action==2) {
        headless=1;
        W=1280; H=800;
    } else {
        if (action==1) {
            linkfd=link_watch();
            if (!connected()) return -1;
        }
        discover();
        if (!action) return 0;
        if (drmIsMaster(card)!=1) return -1;
        allocate(&pages[0]); allocate(&pages[1]);
    }
    signal(SIGCHLD,SIG_IGN);
    pthread_t input;
    if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,queue) ||
        pthread_create(&input,NULL,input_loop,NULL)) return -1;
    pthread_detach(input);
    // Keep input at inherited priority, lower drawing and subsequent children.
    int base=getpriority(PRIO_PROCESS,0);
    if (base<19) (void)setpriority(PRIO_PROCESS,0,base+1);
    printf("nice input=%d render=%d\n",base,getpriority(PRIO_PROCESS,0));
    return (int)(W+65536*H);
}

static int queued;
int rbd_show(const uint8_t *rgba,size_t len,int x,int y,int width,int height) {
    if (len!=4*W*H || x<0 || y<0 || width<1 || height<1 ||
        width>(int)W-x || height>(int)H-y) return -1;
    if (headless) { printf("damage %d %d %d %d\n",x,y,width,height); return 0; }
    if (until) { queued=1; return 0; }
    if (!flips && (width!=(int)W || height!=(int)H)) return -1;
    queued=0;
    present(rgba,(struct area){x,y,x+width,y+height});
    return 0;
}

int rbd_stop(unsigned id) {
    if (id<1 || id>CLIENTS || !clients[id].front) return -1;
    struct client *c=clients+id;
    syscall(SYS_pidfd_send_signal,c->pidfd,SIGKILL,NULL,0);
    close(c->pidfd);
    close(c->panel.win.sock);
    rbd_win_destroy(&c->panel.win);
    free(c->front);
    *c=(struct client){0};
    printf("closed %u\n",id);
    return 0;
}

int rbd_launch(unsigned id,unsigned w,unsigned h) {
    if (id<1 || id>CLIENTS || clients[id].front || !w || !h || w>W || h>H) return -1;
    int f[2];
    if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,f)) return -1;
    pid_t owner=getpid(), pid=fork();
    if (!pid) {
        if (prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=owner ||
            prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0) || dup2(f[1],3)!=3 ||
            syscall(SYS_close_range,4u,~0u,0u)) _exit(126);
        signal(SIGCHLD,SIG_DFL);
        int nil=open("/dev/null",O_RDWR|O_CLOEXEC);
        if (nil<0 || dup2(nil,0) || dup2(nil,1)!=1 || dup2(nil,2)!=2) _exit(126);
        execl("/proc/self/exe","rbd-session","--panel",(char *)NULL);
        _exit(127);
    }
    close(f[1]);
    if (pid<0) { close(f[0]); return -1; }
    struct client *c=clients+id;
    c->pidfd=syscall(SYS_pidfd_open,pid,0);
    uint32_t size=w+h*65536;
    if (c->pidfd<0 || !(c->front=calloc(w*h,4)) ||
        send(f[0],&size,sizeof size,MSG_DONTWAIT|MSG_NOSIGNAL)!=sizeof size ||
        rbd_offer(&c->panel.win,f[0],id,w,h)) {
        if (c->pidfd>=0) close(c->pidfd);
        close(f[0]); free(c->front); c->front=NULL;
        return -1;
    }
    static uint64_t serial;
    c->panel.grant=++serial;
    c->deadline=millis()+5000;
    printf("launch %u pid %d\n",id,pid);
    return 0;
}

int rbd_copy(unsigned id,uint8_t *dst,size_t len,int x,int y) {
    if (id<1 || id>CLIENTS || !clients[id].front || len!=4*W*H) return -1;
    struct client *c=clients+id;
    RbdClientWin *w=&c->panel.win;
    if (x<0 || y<0 || (int)w->width>(int)W-x || (int)w->height>(int)H-y) return -1;
    c->x=x; c->y=y;
    if (w->epoch==1) return 0;
    for (unsigned j=0;j<w->height;j++)
        memcpy(dst+4*((j+y)*W+x),c->front+4*j*w->width,4*w->width);
    return 1;
}

// Only the local controller can request this listing. Never log field values.
int rbd_tree(unsigned id) {
    if (id<1 || id>CLIENTS || !clients[id].front) return -1;
    struct client *c=clients+id;
    RbdPanel *p=&c->panel;
    printf("window %u %llu.%u\n",id,(unsigned long long)p->grant,p->win.epoch);
    for (unsigned i=0;i<p->count;i++) {
        const RbdNode *n=&p->nodes[i];
        printf("%s %d %d %d %d ",n->role==RBD_ROLE_BUTTON?"button":"label",
            c->x+n->x1,c->y+n->y1,n->x2-n->x1,n->y2-n->y1);
        for (const unsigned char *s=(const unsigned char *)n->name;*s;s++)
            putchar(*s>=32 && *s<=126?*s:'?');
        putchar('\n');
    }
    puts("end");
    return 0;
}

int rbd_input(unsigned id,const uint8_t *data,size_t n) {
    if (id<1 || id>CLIENTS || !clients[id].front || !n || n>LINE) return -1;
    RbdClientWin *w=&clients[id].panel.win;
    if (n>=6 && !memcmp(data,"click ",6)) {
        RbdPanel *p=&clients[id].panel;
        char prefix[48],name[32];
        size_t k=snprintf(prefix,sizeof prefix,"click %llu.%u ",(unsigned long long)p->grant,w->epoch);
        if (k<n && n-k<sizeof name && !memcmp(data,prefix,k)) {
            memcpy(name,data+k,n-k); name[n-k]=0;
            if (rbd_dispatch(p,p->grant,w->epoch,name)==1) { puts("sent"); return 0; }
        }
        puts("refused");
        return -1;
    }
    RbdWireHdr h={RBD_PROTO_MAGIC,RBD_OP_INPUT,id,w->epoch,n};
    struct iovec v[]={{&h,sizeof h},{(void *)data,n}};
    struct msghdr msg={.msg_iov=v,.msg_iovlen=2};
    if (sendmsg(w->sock,&msg,MSG_NOSIGNAL|MSG_DONTWAIT)!=(ssize_t)(sizeof h+n)) {
        puts("input refused");
        return -1;
    }
    return 0;
}

// One packet per ready client. Address at most one input before the next client sweep.
int rbd_next(uint8_t *data,size_t cap) {
    static unsigned cursor;
    static int after_client;
    if (cap<LINE) return -1;
    for (;;) {
        struct pollfd f[CLIENTS+3]={{queue[0],POLLIN,0},{linkfd,POLLIN,0}};
        f[CLIENTS+2]=(struct pollfd){until?card:-1,POLLIN,0};
        int timeout=-1;
        int64_t now=millis();
        if (until) {
            if (now>=until) return -1;
            timeout=(int)(until-now);
        }
        for (unsigned i=1;i<=CLIENTS;i++) {
            struct client *c=clients+i;
            f[i+1]=(struct pollfd){c->front?c->panel.win.sock:-1,POLLIN,0};
            if (c->deadline) {
                int64_t left=c->deadline-now;
                if (left<=0) return LOST+i;
                if (timeout<0 || left<timeout) timeout=left;
            }
        }
        int rc=poll(f,CLIENTS+3,timeout);
        if (rc<0 && errno==EINTR) continue;
        if (rc<0) return -1;
        if (f[1].revents) {
            char buf[4096];
            if (recv(linkfd,buf,sizeof buf,MSG_DONTWAIT)<=0 || !connected()) return -1;
        }
        if (f[CLIENTS+2].revents) {
            drmEventContext ctx={.version=2,.page_flip_handler=flipped};
            if (!(f[CLIENTS+2].revents&POLLIN) || drmHandleEvent(card,&ctx) || until) return -1;
            if (queued) return 120; // reborrow the newest frame, never retain a Blood pointer
        }
        if (after_client && f[0].revents) goto input;
        for (unsigned k=0;k<CLIENTS;k++) {
            unsigned i=1+(cursor+k)%CLIENTS;
            if (!f[i+1].revents) continue;
            struct client *c=clients+i;
            RbdClientWin *w=&c->panel.win;
            int step=rbd_receive(&c->panel,c->front,w->width*4,w->size);
            if (step<0) return LOST+i;
            if (step) {
                cursor=i; c->deadline=0; after_client=1;
                if (headless) printf("frame %u %u\n",i,w->epoch);
                return COMMIT+i;
            }
        }
input:
        after_client=0;
        if (f[0].revents) {
            ssize_t n=recv(queue[0],data,cap,MSG_TRUNC);
            return n>0 && n<=LINE?(int)n:-1;
        }
    }
}
