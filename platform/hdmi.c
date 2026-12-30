// Single HDMI output. Render and present at the preferred progressive mode.
#define _GNU_SOURCE
#include "session.h"
#include "client-abi/rbd_scene.h"
#include <signal.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include "display_time.h"

#include <pthread.h>
#include <sys/resource.h>
#include <sys/random.h>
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
#include "netlink.h"
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>
#include "documents.h"

static unsigned W,H;
static int card;
static uint32_t connector, crtc, plane, fb_prop, format;
static drmModeModeInfo mode;
static int linkfd=-1, headless, virtual_view;
struct page { uint32_t fb, pitch; uint8_t *data; };
static struct page pages[2];
static uint64_t flips;
static struct page *scanning,*submitted;
static uintptr_t cookie;
static int game_fd=-1;
static unsigned capture_id;
static int direct,trace_flips;
static struct {
    uint32_t plane,fb,next,fb_id,x_id,y_id;
    struct { uint32_t handle,fb; } images[4];
    int changing,disable;
    RbdClientWin *ack;
    uint64_t count;
} scan;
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

static void discover(int inherited) {
    card=inherited?SEAT_CARD:open("/dev/dri/card0",O_RDWR|O_CLOEXEC);
    if (card<0 || drmSetClientCap(card,DRM_CLIENT_CAP_ATOMIC,1)) fail("atomic KMS");
    uint64_t identified=0;
    if (drmGetCap(card,DRM_CAP_CRTC_IN_VBLANK_EVENT,&identified) || !identified)
        { errno=ENOTSUP; fail("identified flip events"); }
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
    // Only the explicit, trusted direct session can accept a DMA-BUF.
    if (direct) for (unsigned i=0;i<list->count_planes && !scan.plane;i++) {
        drmModePlane *p=drmModeGetPlane(card,list->planes[i]);
        if (!p) continue;
        uint64_t type;
        property(p->plane_id,DRM_MODE_OBJECT_PLANE,"type",&type);
        int supported=0;
        for (unsigned j=0;j<p->count_formats;j++) supported|=p->formats[j]==DRM_FORMAT_XRGB8888;
        if (!p->fb_id && type==DRM_PLANE_TYPE_OVERLAY && supported)
            for (int j=0;j<r->count_crtcs && j<32;j++)
                if (crtc==r->crtcs[j] && (p->possible_crtcs&(1U<<j))) scan.plane=p->plane_id;
        drmModeFreePlane(p);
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

static void discard_images(void) {
    for (unsigned i=0;i<4;i++) if (scan.images[i].fb) {
        drmModeRmFB(card,scan.images[i].fb);
        drmCloseBufferHandle(card,scan.images[i].handle);
        scan.images[i].fb=0;
    }
}

static int complete_page(uintptr_t token) {
    if (!until || millis()>=until || (!submitted && !scan.changing) || (submitted && submitted==scanning) ||
        !token || token!=cookie) return -1;
    if (submitted) scanning=submitted;
    if (scan.changing) {
        if (!scan.next) { discard_images(); scan.disable=0; }
        scan.fb=scan.next;
        scan.changing=0;
        if (scan.fb) scan.count++;
        // This acknowledges retirement of the PREVIOUS image. The VC4
        // swapchain keeps the new image reserved across callback return.
        if (scan.ack && rbd_offer_release(scan.ack)) shutdown(scan.ack->sock,SHUT_RDWR);
        scan.ack=NULL;
    }
    submitted=NULL;
    until=0;
    flips++;
    return 0;
}

// Read back KMS state only after the event. No release on a mismatched
// controller, stale vblank or unexpected framebuffer. Never poll a client.
static int plane_matches(uint32_t id,uint32_t fb) {
    struct drm_mode_get_plane state={.plane_id=id};
    return !drmIoctl(card,DRM_IOCTL_MODE_GETPLANE,&state) &&
           state.crtc_id==(fb?crtc:0) && state.fb_id==fb;
}

static int valid_flip(uint32_t output,uint32_t seq,uint32_t prev,uint32_t current) {
    return output==crtc && (!flips || (seq!=prev && seq-prev<=INT32_MAX)) &&
           current-seq<=INT32_MAX;
}

static void flipped(int fd,unsigned seq,unsigned sec,unsigned usec,unsigned output,void *token) {
    static uint32_t prev;
    uint64_t current,ns;
    struct page *primary=submitted?submitted:scanning;
    if (fd!=card || !primary || !until || drmCrtcGetSequence(card,crtc,&current,&ns) ||
        !valid_flip(output,seq,prev,(uint32_t)current) || !plane_matches(plane,primary->fb) ||
        ((scan.changing || scan.fb) && !plane_matches(scan.plane,scan.changing?scan.next:scan.fb)) ||
        complete_page((uintptr_t)token)) { errno=EPROTO; fail("unconfirmed flip"); }
    prev=seq;
    if (flips<=8 || trace_flips)
        printf("flip=%u sequence=%u time=%u.%06u primary=%u overlay=%u direct=%llu\n",
            (unsigned)flips,seq,sec,usec,scanning->fb,scan.fb,(unsigned long long)scan.count);
}

struct area { unsigned x,y,r,b; };
static struct area cover(struct area a,struct area b) {
    return (struct area){a.x<b.x?a.x:b.x,a.y<b.y?a.y:b.y,a.r>b.r?a.r:b.r,a.b>b.b?a.b:b.b};
}
static unsigned px,py;
static int pointer_on,dimmed;
static int64_t dim_due;
enum { DIM_DELAY=600000 };

// Keep the cursor out of committed client buffers and screen captures.
int rbd_cursor(int x,int y) {
    if (x<0 || x>=(int)W || y<0 || y>=(int)H) return -1;
    px=x; py=y; pointer_on=1;
    return 0;
}
static uint32_t output_rgb(uint32_t rgb) {
    return dimmed?(rgb&0xfcfcfc)>>2:rgb;
}
static void draw_cursor(struct page *p) {
    if (pointer_on && !capture_id) for (unsigned j=0;j<16 && py+j<H;j++) {
        uint32_t *row=(uint32_t *)(p->data+(size_t)(py+j)*p->pitch);
        for (unsigned i=0;i<=j/2 && px+i<W;i++)
            row[px+i]=output_rgb((!i || i==j/2 || j==15)?0x151515:0xffffff);
    }
}
static int retiring_overlay(void) {
    return scan.fb && (scan.disable || !capture_id);
}
static void set_overlay(drmModeAtomicReq *req,uint32_t fb,int x,int y) {
    uint32_t p=scan.plane,t=DRM_MODE_OBJECT_PLANE;
    if (!scan.fb_id) scan.fb_id=property(p,t,"FB_ID",NULL);
    if (drmModeAtomicAddProperty(req,p,scan.fb_id,fb)<0) fail("overlay framebuffer");
    if (!fb) { add(req,p,t,"CRTC_ID",0); return; }
    if (!scan.x_id) scan.x_id=property(p,t,"CRTC_X",NULL);
    if (!scan.y_id) scan.y_id=property(p,t,"CRTC_Y",NULL);
    if (drmModeAtomicAddProperty(req,p,scan.x_id,x)<0 ||
        drmModeAtomicAddProperty(req,p,scan.y_id,y)<0) fail("overlay position");
    if (scan.fb) return;
    add(req,p,t,"CRTC_ID",crtc);
    add(req,p,t,"SRC_X",0); add(req,p,t,"SRC_Y",0);
    add(req,p,t,"SRC_W",640<<16); add(req,p,t,"SRC_H",480<<16);
    add(req,p,t,"CRTC_W",640); add(req,p,t,"CRTC_H",480);
}

static int submit(drmModeAtomicReq *req,unsigned flags) {
    if (until || cookie==UINTPTR_MAX) return -1;
    if (drmModeAtomicCommit(card,req,flags|DRM_MODE_ATOMIC_NONBLOCK|DRM_MODE_PAGE_FLIP_EVENT,(void *)++cookie))
        return -1;
    until=millis()+2000;
    return 0;
}

static int disable_overlay(RbdClientWin *w) {
    // Retire and downgrade both require a real disable flip before reuse.
    drmModeAtomicReq *req=drmModeAtomicAlloc();
    if (!req) return -1;
    set_overlay(req,0,0,0);
    int rc=submit(req,0);
    drmModeAtomicFree(req);
    if (rc) return -1;
    scan.next=0; scan.changing=1; scan.ack=w;
    return 0;
}

static void copy_damage(struct page *p,const uint8_t *rgba,struct area a) {
    for (unsigned y=a.y;y<a.b;y++) {
        uint8_t *row=p->data+(size_t)y*p->pitch;
        if (!dimmed && format==DRM_FORMAT_XBGR8888) memcpy(row+4*a.x,rgba+4*(W*y+a.x),4*(a.r-a.x));
        else for (unsigned x=4*a.x;x<4*a.r;x+=4) {
            const uint8_t *b=rgba+4*W*y+x;
            uint32_t rgb=format==DRM_FORMAT_XBGR8888?(b[2]<<16)|(b[1]<<8)|b[0]:(b[0]<<16)|(b[1]<<8)|b[2];
            ((uint32_t *)row)[x/4]=output_rgb(rgb);
        }
    }
}

static void present(const uint8_t *rgba, struct area d) {
    // Each page is two commits old. Copy the two rectangles separately
    // when their bounding box would move more pixels.
    static struct area last;
    if (submitted) { errno=EBUSY; fail("page in flight"); }
    struct page *p=scanning==pages?pages+1:pages;
    struct area a=scanning?cover(d,last):d;
    if (scanning && (size_t)(a.r-a.x)*(a.b-a.y)>
            (size_t)(last.r-last.x)*(last.b-last.y)+(size_t)(d.r-d.x)*(d.b-d.y)) {
        copy_damage(p,rgba,last);
        copy_damage(p,rgba,d);
    } else copy_damage(p,rgba,a);
    last=d;
    draw_cursor(p);
    drmModeAtomicReq *req=drmModeAtomicAlloc();
    if (!req || drmModeAtomicAddProperty(req,plane,fb_prop,p->fb)<0) fail("framebuffer");
    uint32_t flags=0,blob=0;
    if (!scanning) {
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
    if (retiring_overlay()) {
        set_overlay(req,0,0,0);
        scan.changing=1; scan.next=0;
    }
    submitted=p;
    if (submit(req,flags)) fail("commit");
    drmModeAtomicFree(req);
    if (blob) drmModeDestroyPropertyBlob(card,blob);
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
    int up=TEMP_FAILURE_RETRY(read(f,&c,1))==1 && c=='1';
    close(f);
    return up;
}

// Each slot has a new private socket, surface pair and pidfd on every launch.
// The renderer never sees the display, control FIFO, or another client's buffers.
enum { NATIVE_CLIENTS=APP_END-1, CLIENTS=NATIVE_CLIENTS+2, COMMIT=100, LOST=150, LINE=96 };
struct client {
    RbdPanel panel;
    RbdClientWin next;
    uint8_t *front;
    int pidfd, x, y;
    int64_t deadline;
};
static struct client clients[CLIENTS+1];

static int64_t millis(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC,&ts)) fail("monotonic clock");
    return ts.tv_sec*1000LL+ts.tv_nsec/1000000;
}

// A blocked client or flip cannot stop input collection. Commands are discrete
// packets. A full mailbox applies backpressure only to the input producer.
static int queue[2];
static int result[2]={-1,-1};
static int writing;

// Only the controller can submit a redacted image. No client has a capture
// request channel. Only one write can be pending, and no name is replaced.
static void *save_capture(void *capture) {
    int d=locked_notes();
    int rc=d<0?-1:publish(d,"Capture.ppm",capture,HEADER+RGB_BYTES,1);
    free(capture);
    if (d>=0) close(d);
    if (TEMP_FAILURE_RETRY(send(result[1],&rc,sizeof rc,MSG_NOSIGNAL))!=sizeof rc) shutdown(result[1],SHUT_RDWR);
    return NULL;
}

int rbd_capture(const unsigned char *rgb,size_t n) {
    if (writing || n!=RGB_BYTES) return -1;
    if (result[0]<0 && socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,result)) return -1;
    unsigned char *capture=malloc(HEADER+n);
    if (!capture) return -1;
    memcpy(capture,PPM,HEADER);
    memcpy(capture+HEADER,rgb,n);
    pthread_t writer;
    if (pthread_create(&writer,NULL,save_capture,capture)) { free(capture); return -1; }
    pthread_detach(writer);
    writing=1;
    return 0;
}


// A trusted launcher can prequeue a verified rbd-time report. It affects
// the display estimate only. Never use this value for authorization.
static int clock_report(void) {
    const char *grant=getenv("RBD_TIME_REPORT");
    if (!grant) return 0;
    uint64_t report[3];
    struct sockaddr_storage peer;
    socklen_t len=sizeof peer;
    struct timespec t;
    if (strcmp(grant,"8")) return -1;
    ssize_t n=-1;
    if (!getpeername(8,(struct sockaddr *)&peer,&len) && peer.ss_family==AF_UNIX) {
        do { n=recv(8,report,sizeof report,MSG_DONTWAIT); } while (n<0 && errno==EINTR);
    }
    if (close(8) || n!=sizeof report || clock_gettime(CLOCK_BOOTTIME,&t)) return -1;
    uint64_t utc=be64toh(report[0]),start=be64toh(report[1]),end=be64toh(report[2]);
    uint64_t now=t.tv_sec*1000000000ULL+t.tv_nsec;
    if (utc<1577836800000000000ULL || utc>=4102444800000000000ULL || start>end ||
        end-start>2000000000ULL || end>now || now-end>5000000000ULL || utc<=end) return -1;
    char base[32];
    snprintf(base,sizeof base,"%llu",(utc-(start+(end-start)/2)+500000000ULL)/1000000000ULL);
    return unsetenv("RBD_TIME_REPORT") || setenv("RBD_TIME_BASE",base,1);
}

int rbd_start(int action) {
    if (prctl(PR_SET_DUMPABLE,0) || prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)) return -1;
    setvbuf(stdout,NULL,_IONBF,0);
    int inherited=action==9;
    if (clock_report() || (inherited && seat_inherit())) return -1;
    virtual_view=action==6;
    if (virtual_view) action=2;
    direct=action==5;
    const char *trace=getenv("RBD_FLIP_TRACE");
    trace_flips=trace && !strcmp(trace,"1");
    if (direct) action=3;
    if (action==3 || action==4) {
        int kind=0;
        struct sockaddr_storage addr;
        socklen_t n=sizeof addr,k=sizeof kind;
        if (getpeername(3,(struct sockaddr *)&addr,&n) || addr.ss_family!=AF_UNIX ||
            getsockopt(3,SOL_SOCKET,SO_TYPE,&kind,&k) || kind!=SOCK_SEQPACKET ||
            fcntl(3,F_SETFD,FD_CLOEXEC)) return -1;
        game_fd=3;
        action-=2;
    }
    if (action==2) {
        headless=1;
        W=1280; H=800;
    } else {
        if (action==1) {
            linkfd=link_watch();
            if (!connected()) return -1;
        }
        discover(inherited);
        if (!action) return 0;
        if (drmIsMaster(card)!=1) return -1;
        allocate(&pages[0]); allocate(&pages[1]);
    }
    signal(SIGCHLD,SIG_IGN);
    pthread_t input;
    if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,queue)) return -1;
    struct timeval limit={2,0};
    if (setsockopt(queue[1],SOL_SOCKET,SO_SNDTIMEO,&limit,sizeof limit)) return -1;
    rbd_seat(queue[1],!headless,W,H);
    if (pthread_create(&input,NULL,rbd_read_input,NULL)) return -1;
    pthread_detach(input);
    // Keep input at inherited priority, lower drawing and subsequent children.
    int base=getpriority(PRIO_PROCESS,0);
    if (base<19) (void)setpriority(PRIO_PROCESS,0,base+1);
    printf("nice input=%d render=%d\n",base,getpriority(PRIO_PROCESS,0));
    return (int)(W+65536*H);
}

// During a title drag retain only the pixels obscured by the moving window.
// Never hold a borrowed Blood pointer. A cache miss falls back to full repaint.
static uint8_t *under;
static struct area saved;
int rbd_under(uint8_t *pixels,size_t len,int x,int y,int w,int h,int moving) {
    if (!moving && under) {
        munmap(under,4*(saved.r-saved.x)*(saved.b-saved.y));
        under=NULL;
    }
    if (!pixels || w<=0 || h<=0 || len!=4*W*H || x<0 || y<0 || w>(int)W-x || h>(int)H-y ||
        (size_t)w*h>1024*1024) return 0;
    size_t row=4u*w;
    if (moving) {
        if (!under || (unsigned)w!=saved.r-saved.x || (unsigned)h!=saved.b-saved.y) return 0;
        for (int j=0;j<h;j++) memcpy(pixels+4*(W*(saved.y+j)+saved.x),under+row*j,row);
    } else {
        under=mmap(NULL,row*h,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        if (under==MAP_FAILED) { under=NULL; return 0; }
    }
    for (int j=0;j<h;j++) memcpy(under+row*j,pixels+4*(W*(y+j)+x),row);
    saved=(struct area){x,y,x+w,y+h};
    return 1;
}

enum { DAMAGE=1, REBORROW=2 };
static int queued;
static struct area pending;
int rbd_show(const uint8_t *rgba,size_t len,int x,int y,int width,int height) {
    if (virtual_view) { if (getenv("RBD_NOTIFY")) puts("changed"); return 0; }
    if (len!=4*W*H || x<0 || y<0 || width<1 || height<1 ||
        width>(int)W-x || height>(int)H-y) return -1;
    if (headless) { printf("damage %d %d %d %d\n",x,y,width,height); return 0; }
    struct area d={x,y,x+width,y+height};
    if (until) {
        pending=queued?cover(pending,d):d;
        queued=DAMAGE;
        return 0;
    }
    // Event 200 reborrows the current framebuffer. An intervening game
    // commit instead supplies fresh damage that must join the old area.
    if (queued) d=queued==REBORROW?pending:cover(pending,d);
    if (!scanning && (width!=(int)W || height!=(int)H)) return -1;
    queued=0;
    present(rgba,d);
    return 0;
}

// A small lifecycle history for Logs. No input, document names or arguments.
static void event_notice(unsigned id,unsigned kind) {
    static uint8_t history[4+15*6]={'e','v','t',' '};
    static unsigned count;
    if (!id || id>NATIVE_CLIENTS) return;
    if (count==15) { memmove(history+4,history+10,14*6); count--; }
    uint8_t *row=history+4+6*count++;
    uint32_t seconds=(uint32_t)display_time();
    memcpy(row,&seconds,4);
    row[4]=id; row[5]=kind;
    if (clients[APP_LOGS].front && clients[APP_LOGS].panel.win.epoch>=2) rbd_input(APP_LOGS,history,4+6*count);
}

int rbd_stop(unsigned id) {
    if (id<APP_TRACKER || id>CLIENTS || !clients[id].front) return -1;
    struct client *c=clients+id;
    if (id==APP_END && c->pidfd<0) {
        capture_id=0; rbd_grab(0);
        if (scan.fb || scan.next) scan.disable=1;
        scan.ack=NULL;
        if (direct) printf("direct frames=%llu\n",(unsigned long long)scan.count);
    }
    if (c->pidfd>=0) {
        syscall(SYS_pidfd_send_signal,c->pidfd,SIGKILL,NULL,0);
        close(c->pidfd);
    }
    close(c->panel.win.sock);
    if (c->next.size) rbd_win_destroy(&c->next);
    rbd_win_destroy(&c->panel.win);
    free(c->front);
    *c=(struct client){0};
    event_notice(id,3);
    printf("closed %u\n",id);
    return 0;
}

// Budget includes transient swapchains during a resize. Each pixel also has
// a server snapshot plus the sealed transfer buffers.
static int fits(unsigned w,unsigned h,size_t old) {
    if (!w || !h || w>W || h>H) return 0;
    size_t bytes=(size_t)w*h*4;
    // Three old mappings (two ABI, one Blood) overlap the new pair.
    // Reserve 40 MiB of RLIMIT_AS for everything else. Budget the reverse
    // transition too, so a maximized window still has room to restore.
    const size_t limit=56*1024*1024, page=64*1024; // largest supported Linux page
    size_t mapped=(bytes+page-1)/page*page;
    old=(old+page-1)/page*page;
    if (3*old+2*mapped>limit || 2*old+3*mapped>limit) return 0;
    for (unsigned i=1;i<=CLIENTS;i++)
        if (clients[i].front) bytes+=clients[i].panel.win.size+clients[i].next.size;
    return bytes<=24*1024*1024;
}

static unsigned night;
int rbd_setting(unsigned id) {
    if (id!=APP_PREFS && id!=APP_KEYMAP) return 0;
    const RbdPanel *p=&clients[id].panel;
    int value=p->count?!!(p->nodes[0].flags&RBD_FLAG_OPTION):saved_setting(id);
    if (id==APP_KEYMAP) {
        // Keymap publishes the four input checkboxes in layout order.
        unsigned bit=2;
        for (unsigned i=1;i<p->count && bit<=16;i++) if (p->nodes[i].role==RBD_ROLE_CHECK) {
            if (p->nodes[i].flags&RBD_FLAG_CHECKED) value|=bit;
            bit*=2;
        }
        // A failed load publishes no complete set of layout controls.
        if (!p->count || bit==32) rbd_keymap(value);
    }
    else night=value;
    return value;
}

int rbd_resize(unsigned id,unsigned w,unsigned h) {
    if (!id || id>CLIENTS || !clients[id].front) return -1;
    struct client *c=clients+id;
    RbdClientWin *win=&c->panel.win;
    if (c->next.size) return -1;
    if (win->width==w && win->height==h) return 0;
    if (id>NATIVE_CLIENTS || !fits(w,h,win->size)) return -1;
    RbdWireHdr req={RBD_PROTO_MAGIC,RBD_OP_RESIZE,id,win->epoch,w+h*65536};
    if (TEMP_FAILURE_RETRY(send(win->sock,&req,sizeof req,MSG_NOSIGNAL|MSG_DONTWAIT))!=sizeof req) return -1;
    if (rbd_offer(&c->next,win->sock,id,w,h)) {
        shutdown(win->sock,SHUT_RDWR);
        memset(&c->next,0,sizeof c->next);
        return -1;
    }
    c->deadline=millis()+5000;
    return 0;
}

// Acknowledge only after the last old commit has been released. Preserve
// monotone epochs and the client process across the switch.
static int configure(struct client *c) {
    RbdClientWin *old=&c->panel.win;
    RbdWireHdr a;
    if (!c->next.size || c->panel.awaiting || c->panel.staged ||
        TEMP_FAILURE_RETRY(recv(old->sock,&a,sizeof a,MSG_TRUNC|MSG_DONTWAIT))!=sizeof a ||
        a.magic!=RBD_PROTO_MAGIC || a.op!=RBD_OP_ACK || a.win_id!=old->win_id ||
        a.epoch!=old->epoch || a.len!=c->next.size) return -1;
    uint8_t *data=calloc(1,c->next.size);
    if (!data) return -1;
    free(c->front); c->front=data;
    c->next.epoch=old->epoch;
    rbd_win_destroy(old);
    *old=c->next;
    c->next=(RbdClientWin){0};
    c->panel.count=0;
    return 0;
}

static int inherit_fd(int from,int to) {
    return from==to?fcntl(to,F_SETFD,0):dup2(from,to)<0?-1:0;
}

int rbd_launch(unsigned id,unsigned w,unsigned h) {
    if (id<APP_TRACKER || id>CLIENTS || clients[id].front || !fits(w,h,0)) return -1;
    // A game is an already running peer. Only --game-direct permits PRIME imports.
    if (id==APP_END && game_fd>=0) {
        int sock=game_fd;
        game_fd=-1;
        struct client *c=clients+id;
        c->pidfd=-1;
        if (w!=640 || h!=480 || !(c->front=calloc(w*h,4)) || rbd_offer(&c->panel.win,sock,id,w,h)) {
            close(sock); free(c->front); c->front=NULL; return -1;
        }
        c->deadline=millis()+15000;
        return 0;
    }
    int f[2];
    // Optional trusted toolkit clients are limited to the headless integration run.
    if (id>NATIVE_CLIENTS && (!getenv("RBD_TEST_TOOLKITS") || !headless || w!=PANEL_W || h!=PANEL_H)) return -1;
    if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,f)) return -1;
    pid_t owner=getpid(), pid=fork();
    if (!pid) {
        if (prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=owner ||
            prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0) || inherit_fd(f[1],3) ||
            syscall(SYS_close_range,4u,~0u,0u)) _exit(126);
        // No child exec before a pidfd and the first offer. On setup failure
        // the parent closes its end. Never signal a possibly recycled PID.
        char first;
        if (TEMP_FAILURE_RETRY(recv(3,&first,1,MSG_PEEK))!=1) _exit(126);
        signal(SIGCHLD,SIG_DFL);
        int nil=open("/dev/null",O_RDWR|O_CLOEXEC);
        if (nil<0 || inherit_fd(nil,0) || inherit_fd(nil,1) || inherit_fd(nil,2)) _exit(126);
        if (id>NATIVE_CLIENTS) {
            const char *path=id==NATIVE_CLIENTS+1?"./qt-panel":"./gtk-panel";
            execle(path,path,NULL,(char *const[]){"QT_QPA_PLATFORM=rbd","GDK_BACKEND=rbd","HOME=/nonexistent","LC_ALL=C.UTF-8",NULL});
            _exit(127);
        }
        execl("/proc/self/exe","rbd-session","--panel",(char *)NULL);
        _exit(127);
    }
    close(f[1]);
    if (pid<0) { close(f[0]); return -1; }
    struct client *c=clients+id;
    c->pidfd=syscall(SYS_pidfd_open,pid,0);
    c->panel.recording=virtual_view && id<=NATIVE_CLIENTS;
    uint32_t size[2]={w+h*65536,night|2*c->panel.recording};
    if (c->pidfd<0 || !(c->front=calloc(w*h,4)) ||
        (id<=NATIVE_CLIENTS && TEMP_FAILURE_RETRY(send(f[0],&size,sizeof size,MSG_DONTWAIT|MSG_NOSIGNAL))!=sizeof size) ||
        rbd_offer(&c->panel.win,f[0],id,w,h)) {
        if (c->pidfd>=0) {
            syscall(SYS_pidfd_send_signal,c->pidfd,SIGKILL,NULL,0);
            close(c->pidfd);
            c->pidfd=-1;
        }
        close(f[0]); free(c->front); c->front=NULL;
        return -1;
    }
    static uint64_t serial;
    c->panel.grant=++serial;
    c->deadline=millis()+5000;
    event_notice(id,1);
    printf("launch %u pid %d\n",id,pid);
    return 0;
}

int rbd_copy_clip(unsigned id,uint8_t *dst,size_t len,int x,int y,int l,int t,int r,int b) {
    if (id<APP_TRACKER || id>CLIENTS || !clients[id].front || len!=(virtual_view?0:4*W*H)) return -1;
    struct client *c=clients+id;
    RbdClientWin *w=&c->panel.win;
    if (c->next.size) return 0;
    if (x<0 || y<0 || (int)w->width>(int)W-x || (int)w->height>(int)H-y) return -1;
    c->x=x; c->y=y;
    if (w->epoch==1) return 0;
    if (virtual_view) return 1;
    if (l<x || t<y || r<=l || b<=t || r-x>(int)w->width || b-y>(int)w->height) return -1;
    for (int j=t;j<b;j++)
        memcpy(dst+4*((size_t)j*W+l),c->front+4*((size_t)(j-y)*w->width+(l-x)),4u*(r-l));
    return 1;
}

int rbd_copy(unsigned id,uint8_t *dst,size_t len,int x,int y) {
    if (id<APP_TRACKER || id>CLIENTS || x<0 || y<0 || x>(int)W || y>(int)H) return -1;
    RbdClientWin *w=&clients[id].panel.win;
    return rbd_copy_clip(id,dst,len,x,y,x,y,x+(int)w->width,y+(int)w->height);
}

// A freshness check for the private local controller, never an access credential.
// The next input consumes the observation. Recheck the renderer and pending resize.
static unsigned observed,request;
static int64_t expires;
static uint64_t observation;
int rbd_ticket(unsigned id,const uint8_t *token,size_t n) {
    unsigned target=request;
    int64_t deadline=expires;
    observed=request=0;
    expires=0;
    if (!id || id>NATIVE_CLIENTS || !clients[id].front || clients[id].next.size) return 0;
    RbdPanel *p=&clients[id].panel;
    if (!p->count || p->awaiting || p->staged) return 0;
    if (!n) {
        if (getrandom(&observation,sizeof observation,GRND_NONBLOCK)!=sizeof observation) return 0;
        observed=id;
        expires=millis()+5000;
    }
    char tag[80];
    size_t len=snprintf(tag,sizeof tag,"%llu.%u.%llu",(unsigned long long)p->grant,
                        p->win.epoch,(unsigned long long)observation);
    if (!n) { printf("ticket %s\n",tag); return 1; }
    return target==id && millis()<deadline && token && n==len && !memcmp(tag,token,n);
}

// Only the local controller can request this listing. Never log field values.
static void emit_bytes(const void *data,size_t n) {
    if (n && fwrite(data,1,n,stdout)!=n) _exit(1);
}

// One private virtual workspace in back-to-front order. The shell chooses
// all slots. A renderer can neither add slots nor request another window.
int rbd_screen(const uint8_t *shell,size_t len,const uint8_t *ids,size_t count) {
    if (!headless) return -1;
    if (!virtual_view) {
        if (!getenv("RBD_TEST_PIXELS") || len!=4*W*H) return -1;
        printf("screen rgba %zu\n",len);
        emit_bytes(shell,len);
        return 0;
    }
    if (len>RBD_DRAW_LIMIT || count>NATIVE_CLIENTS) return -1;
    size_t total=len+8;
    for (size_t i=0;i<count;i++) {
        if (!ids[i] || ids[i]>NATIVE_CLIENTS) return -1;
        const struct client *c=clients+ids[i];
        const RbdPanel *p=&c->panel;
        if (!c->front || c->next.size || p->staged || p->awaiting || !p->count || !p->drawing) return -1;
        total+=4+p->drawing;
    }
    if (total>1048576) return -1;
    uint32_t n=len;
    printf("screen rbs1 %zu\n",total);
    emit_bytes("RBS1",4);
    emit_bytes(&n,4);
    emit_bytes(shell,len);
    for (size_t i=0;i<count;i++) {
        const struct client *c=clients+ids[i];
        n=c->panel.drawing;
        emit_bytes(&n,4);
        emit_bytes(c->front,n);
    }
    return 0;
}

static void quoted(const char *s) {
    putchar('"');
    for (;*s;s++) {
        if (*s=='"' || *s=='\\') putchar('\\');
        putchar(*s);
    }
    putchar('"');
}

static void inspect_tree(const struct client *c,const char *version) {
    const RbdPanel *p=&c->panel;
    static const char *const roles[]={"window","button","label","tab","row","checkbox","field"};
    printf("{\"window\":%u,\"generation\":%llu,\"frame\":\"%s\",\"controls\":[",
        p->win.win_id,(unsigned long long)p->grant,version);
    for (unsigned i=0;i<p->count;i++) {
        const RbdNode *n=p->nodes+i;
        printf("%s{\"id\":",i?",":"");
        if (!i && p->win.win_id<=NATIVE_CLIENTS) printf("0"); else quoted(n->name);
        printf(",\"name\":"); quoted(n->name);
        printf(",\"role\":\"%s\",\"bounds\":[%d,%d,%d,%d],\"enabled\":%s,\"click\":%s",
            roles[n->role],c->x+n->x1,c->y+n->y1,n->x2-n->x1,n->y2-n->y1,
            n->flags&RBD_FLAG_ENABLED?"true":"false",rbd_actionable(n)?"true":"false");
        if (n->role==RBD_ROLE_TAB || n->role==RBD_ROLE_ROW || n->role==RBD_ROLE_CHECK)
            printf(",\"selected\":%s",n->flags&RBD_FLAG_SELECTED?"true":"false");
        if (n->role==RBD_ROLE_CHECK) printf(",\"checked\":%s",n->flags&RBD_FLAG_CHECKED?"true":"false");
        if (!i && n->role==RBD_ROLE_FIELD && p->recording && p->value[0]) { printf(",\"value\":"); quoted(p->value); }
        putchar('}');
    }
    puts("]}");
}

int rbd_tree(unsigned id,int kind,const uint8_t *known,size_t len) {
    if (id<APP_TRACKER || id>CLIENTS || !clients[id].front) { puts("refused"); return -1; }
    struct client *c=clients+id;
    RbdPanel *p=&c->panel;
    if (c->next.size || !p->count) { puts("refused"); return -1; }
    if (kind) {
        if (p->awaiting || p->staged) { puts("refused"); return -1; }
        char version[48];
        size_t k=snprintf(version,sizeof version,"%llu.%u",(unsigned long long)p->grant,p->win.epoch);
        if (kind==1) { inspect_tree(c,version); return 0; }
        // Drawing data goes only to the requesting private virtual session.
        // Native RGBA is available solely to the independent headless test harness.
        int ref=headless && !virtual_view && getenv("RBD_TEST_PIXELS");
        if (!ref && (!p->recording || !p->drawing)) { puts("refused"); return -1; }
        unsigned bytes=ref?p->win.size:p->drawing;
        if (len==k && !memcmp(known,version,k)) bytes=0;
        printf("scene %s %u %s %d %d %u %u %u\n",ref?"rgba":"rbv1",id,version,c->x,c->y,p->win.width,p->win.height,bytes);
        emit_bytes(c->front,bytes);
        return 0;
    }
    printf("window %u %llu.%u\n",id,(unsigned long long)p->grant,p->win.epoch);
    for (unsigned i=0;i<p->count;i++) {
        const RbdNode *n=&p->nodes[i];
        printf("%s %d %d %d %d ",rbd_actionable(n)?"button":"label",
            c->x+n->x1,c->y+n->y1,n->x2-n->x1,n->y2-n->y1);
        for (const unsigned char *s=(const unsigned char *)n->name;*s;s++)
            putchar(*s>=32 && *s<=126?*s:'?');
        putchar('\n');
    }
    puts("end");
    return 0;
}

// Only a current, user-activated button can switch between these two views.
static int activate(RbdPanel *p,const char *name) {
    int sent=rbd_dispatch(p,p->grant,p->win.epoch,name);
    if (sent!=1) return sent;
    for (unsigned i=0;i<p->count;i++)
        if ((p->nodes[i].flags&RBD_FLAG_SWITCH) && !strcmp(name,p->nodes[i].name)) {
            if (p->win.win_id==APP_ACTIVITY) return APP_TASKS;
            if (p->win.win_id==APP_TASKS) return APP_ACTIVITY;
        }
    return 1;
}

int rbd_hit(unsigned id,int x,int y) {
    if (!id || id>CLIENTS || !clients[id].front || clients[id].next.size) return 0;
    struct client *c=clients+id;
    RbdPanel *p=&c->panel;
    const char *name=NULL;
    for (unsigned i=0;i<p->count;i++) {
        RbdNode *n=p->nodes+i;
        if (!rbd_actionable(n) || x<c->x+n->x1 || x>=c->x+n->x2 ||
            y<c->y+n->y1 || y>=c->y+n->y2) continue;
        if (name) return 0;
        name=n->name;
    }
    return name?activate(p,name):0;
}

int rbd_input(unsigned id,const uint8_t *data,size_t n) {
    if (id<APP_TRACKER || id>CLIENTS || !clients[id].front || !n || n>LINE) return -1;
    RbdClientWin *w=&clients[id].panel.win;
    if (n>=6 && !memcmp(data,"click ",6)) {
        RbdPanel *p=&clients[id].panel;
        char prefix[48],name[32];
        size_t k=snprintf(prefix,sizeof prefix,"click %llu.%u ",(unsigned long long)p->grant,w->epoch);
        if (!clients[id].next.size && k<n && n-k<sizeof name && !memchr(data,0,n) && !memcmp(data,prefix,k)) {
            memcpy(name,data+k,n-k); name[n-k]=0;
            int rc=activate(p,name);
            if (rc>0) { puts("sent"); return rc==1?0:rc; }
        }
        puts("refused");
        return -1;
    }
    if (id>NATIVE_CLIENTS && clients[id].pidfd>=0) return -1;
    int typed=n>=5 && !memcmp(data,"type ",5);
    if (typed) {
        const RbdPanel *p=&clients[id].panel;
        char tag[48];
        size_t k=snprintf(tag,sizeof tag,"type %llu.%u ",(unsigned long long)p->grant,w->epoch);
        if (!p->recording || clients[id].next.size || p->awaiting || p->staged || k>=n ||
            memcmp(data,tag,k) || memchr(data,0,n) ||
            !((n-k>4 && !memcmp(data+k,"key ",4)) || (n-k>5 && !memcmp(data+k,"text ",5)))) {
            puts("refused");
            return -1;
        }
        data+=k;
        n-=k;
    }
    RbdWireHdr h={RBD_PROTO_MAGIC,typed?RBD_OP_TYPED:RBD_OP_INPUT,id,w->epoch,n};
    struct iovec v[]={{&h,sizeof h},{(void *)data,n}};
    struct msghdr msg={.msg_iov=v,.msg_iovlen=2};
    if (TEMP_FAILURE_RETRY(sendmsg(w->sock,&msg,MSG_NOSIGNAL|MSG_DONTWAIT))!=(ssize_t)(sizeof h+n)) {
        puts("input refused");
        return -1;
    }
    if (typed) puts("queued");
    return 0;
}

static int seat_event(RbdGameEvent e) {
    struct client *c=clients+APP_END;
    if (!c->front || c->pidfd>=0) return -1;
    RbdClientWin *w=&c->panel.win;
    struct { RbdWireHdr h; RbdGameEvent e; } packet={
        {RBD_PROTO_MAGIC,RBD_OP_SEAT,APP_END,w->epoch,sizeof e},e};
    if (TEMP_FAILURE_RETRY(send(w->sock,&packet,sizeof packet,MSG_NOSIGNAL|MSG_DONTWAIT))==sizeof packet) return 0;
    shutdown(w->sock,SHUT_RDWR); // a stuck game cannot retain a pressed key
    return -1;
}

int rbd_game(int enable) {
    static unsigned serial;
    // A second F12 while a flip is pending cannot cancel the retirement.
    if (!enable && (scan.fb || scan.next)) scan.disable=1;
    capture_id=0;
    rbd_grab(0);
    int mode=enable?(scan.plane && direct?RBD_DIRECT:RBD_GRAB):RBD_FREE;
    if ((enable && serial==UINT32_MAX) || seat_event((RbdGameEvent){RBD_FOCUS,mode,0})) return -1;
    if (enable) { capture_id=++serial; rbd_grab(capture_id); }
    return 0;
}

// The kernel validates the PRIME import. Never map peer memory here.
static uint32_t import_frame(int fd,unsigned pitch) {
    uint32_t h[4]={0},strides[4]={pitch},off[4]={0},fb=0;
    off_t bytes=lseek(fd,0,SEEK_END);
    if (pitch!=640*4 || bytes<(off_t)pitch*480 || bytes>4*1024*1024 ||
        drmPrimeFDToHandle(card,fd,h)) return 0;
    // PRIME imports of the same object on one DRM file return one handle.
    // Retain at most a single four-image swapchain until its disable flip.
    for (unsigned i=0;i<4;i++) {
        if (!scan.images[i].fb) {
            if (drmModeAddFB2(card,640,480,DRM_FORMAT_XRGB8888,h,strides,off,&fb,0)) break;
            scan.images[i].handle=h[0]; scan.images[i].fb=fb;
            return fb;
        }
        if (scan.images[i].handle==h[0]) return scan.images[i].fb;
    }
    drmCloseBufferHandle(card,h[0]);
    return 0;
}

static int scan_request(struct client *c) {
    RbdClientWin *w=&c->panel.win;
    RbdWireHdr h;
    struct iovec io={&h,sizeof h};
    union { struct cmsghdr align; char buf[CMSG_SPACE(sizeof(int))]; } ctrl;
    struct msghdr m={.msg_iov=&io,.msg_iovlen=1,.msg_control=ctrl.buf,.msg_controllen=sizeof ctrl.buf};
    ssize_t n=TEMP_FAILURE_RETRY(recvmsg(w->sock,&m,MSG_CMSG_CLOEXEC|MSG_DONTWAIT|MSG_TRUNC));
    if (n<0) return -1;
    int fd=-1,bad=m.msg_flags&(MSG_TRUNC|MSG_CTRUNC);
    for (struct cmsghdr *a=CMSG_FIRSTHDR(&m);a;a=CMSG_NXTHDR(&m,a)) {
        if (a->cmsg_level!=SOL_SOCKET || a->cmsg_type!=SCM_RIGHTS ||
            a->cmsg_len<CMSG_LEN(sizeof(int))) { bad=1; continue; }
        for (size_t j=0;j+sizeof(int)<=a->cmsg_len-CMSG_LEN(0);j+=sizeof(int)) {
            int f;
            memcpy(&f,CMSG_DATA(a)+j,sizeof f);
            if (fd<0) fd=f; else { close(f); bad=1; }
        }
    }
    if (bad || n!=sizeof h || h.magic!=RBD_PROTO_MAGIC || h.win_id!=APP_END ||
        h.op!=RBD_OP_SCAN || !h.epoch || h.epoch!=w->epoch+1 || !!h.len!=(fd>=0) ||
        !scan.plane || until || !scanning || c->panel.staged || c->panel.awaiting) {
        if (fd>=0) close(fd);
        return -1;
    }
    uint32_t fb=fd>=0 && capture_id && direct?import_frame(fd,h.len):0;
    if (fd>=0) close(fd);
    w->epoch=h.epoch;
    c->deadline=0;
    if (fb && fb==scan.fb) return -1;
    if (fb) {
        drmModeAtomicReq *req=drmModeAtomicAlloc();
        if (req) {
            set_overlay(req,fb,c->x,c->y);
            int ok=(scan.fb || !drmModeAtomicCommit(card,req,DRM_MODE_ATOMIC_TEST_ONLY,NULL)) && !submit(req,0);
            drmModeAtomicFree(req);
            if (ok) {
                scan.next=fb; scan.changing=1; scan.ack=w;
                return 0;
            }
        }
        if (!scan.fb) discard_images();
    }
    if (h.len && direct && capture_id) {
        direct=0;
        if (seat_event((RbdGameEvent){RBD_FOCUS,RBD_GRAB,0})) return -1;
        puts("VC4 using copied frames");
    }
    if (!scan.fb) return rbd_offer_release(w);
    return disable_overlay(w);
}

#include "metrics.h"

int rbd_alerts(void) {
    int mask=0;
    for (unsigned i=1;i<=NATIVE_CLIENTS;i++) {
        const RbdPanel *p=&clients[i].panel;
        if (clients[i].front && p->count && (p->nodes[0].flags&RBD_FLAG_NOTICE)) mask|=1U<<(i-1);
    }
    return mask;
}

int rbd_describe(const char *text,size_t n) {
    if (!n || n>512 || memchr(text,0,n)) return -1;
    printf("%.*s\n",(int)n,text);
    return 0;
}

static int64_t minute_due;
int rbd_minute(int mode) {
    static int previous;
    if (!(mode&4)) dim_due=0;
    else if (!dim_due && !dimmed) dim_due=millis()+DIM_DELAY;
    int visible=dimmed?0:mode&3;
    if (visible!=previous) {
        previous=visible;
        generation=((generation+2)&~1ULL)|(visible==2);
        sample_due=visible?millis():0;
    }
    int64_t t=display_time();
    minute_due=0;
    if (!visible || t<0 || t>=4102444800LL) return -1;
    if (!headless) minute_due=millis()+1000*(60-t%60);
    return (int)(t/60);
}

// While a flip is outstanding the game socket is absent from the poll set.
// Let one waiting game packet through after a primary flip, even under
// continuous desktop damage. An overlay-only flip always yields to damage.
static int game_turn(int primary,struct pollfd *slot) {
    struct client *game=clients+APP_END;
    if (!primary || retiring_overlay() || !game->front || game->pidfd>=0) return 0;
    *slot=(struct pollfd){game->panel.win.sock,POLLIN,0};
    return poll(slot,1,0)>0;
}

// One packet per ready client. Address at most one input before the next client sweep.
int rbd_next(uint8_t *data,size_t cap) {
    static unsigned cursor;
    static int after_client;
    if (cap<LINE) return -1;
    for (;;) {
        // A disconnected client may have had its first flip in flight.
        // Retire it even if the desktop has no further damage to present.
        if (!until && retiring_overlay() && disable_overlay(NULL)) return -1;
        if (queued && !until) { queued=REBORROW; return 200; }
        struct pollfd f[CLIENTS+5]={{queue[0],POLLIN,0},{linkfd,POLLIN,0}};
        f[CLIENTS+2]=(struct pollfd){until?card:-1,POLLIN,0};
        f[CLIENTS+3]=(struct pollfd){writing?result[0]:-1,POLLIN,0};
        int timeout=-1;
        int64_t now=millis();
        if (until) {
            if (now>=until) return -1;
            timeout=(int)(until-now);
        }
        for (unsigned i=1;i<=CLIENTS;i++) {
            struct client *c=clients+i;
            // A busy game cannot queue another composition ahead of a hardware flip.
            f[i+1]=(struct pollfd){c->front && !(c->pidfd<0 && until)?c->panel.win.sock:-1,POLLIN,0};
            if (c->deadline) {
                int64_t left=c->deadline-now;
                if (left<=0) return LOST+i;
                if (timeout<0 || left<timeout) timeout=left;
            }
        }
        if (minute_due) {
            int64_t left=minute_due-now;
            if (left<=0) return 204;
            if (timeout<0 || left<timeout) timeout=left;
        }
        if (dim_due) {
            int64_t left=dim_due-now;
            if (left<=0) {
                dim_due=0;
                dimmed=1;
                return 206;
            }
            if (timeout<0 || left<timeout) timeout=left;
        }
        if (!busy && sample_due) {
            if (now>=sample_due) request_metrics(now);
            if (sample_due && (timeout<0 || sample_due-now<timeout)) timeout=sample_due-now;
        }
        f[CLIENTS+4]=(struct pollfd){busy?sensor:-1,POLLIN,0};
        int rc=poll(f,CLIENTS+5,timeout);
        if (rc>0 && f[CLIENTS+3].revents) {
            int status;
            writing=0;
            if (TEMP_FAILURE_RETRY(recv(result[0],&status,sizeof status,0))!=sizeof status) return -1;
            return status==0?201:status==-2?202:203;
        }
        if (rc<0 && errno==EINTR) continue;
        if (rc<0) return -1;
        if (f[1].revents) {
            char buf[4096];
            ssize_t n=TEMP_FAILURE_RETRY(kernel_datagram(linkfd,buf,sizeof buf));
            if (n<0 && errno!=EAGAIN && errno!=ENOBUFS) return -1;
            if ((n>0 || (n<0 && errno==ENOBUFS)) && !connected()) return -1;
        }
        if (f[CLIENTS+2].revents) {
            int primary=submitted!=NULL;
            drmEventContext ctx={.version=3,.page_flip_handler2=flipped};
            if (!(f[CLIENTS+2].revents&POLLIN) || drmHandleEvent(card,&ctx) || until) return -1;
            if (retiring_overlay()) continue;
            if (queued) {
                if (!game_turn(primary,&f[APP_END+1])) continue;
                cursor=APP_END-1;
            }
        }
        if (f[CLIENTS+4].revents) {
            struct sample s;
            ssize_t n=TEMP_FAILURE_RETRY(recv(sensor,&s,sizeof s,MSG_DONTWAIT));
            if (n>=0 || errno!=EAGAIN) busy=0;
            if (!busy && n!=sizeof s) {
                close(sensor); sensor=-1;
            } else if (!busy && s.generation==generation) {
                memcpy(data,&s.data,sizeof s.data);
                return 205;
            }
        }
        if (after_client && f[0].revents) goto input;
        for (unsigned k=0;k<CLIENTS;k++) {
            unsigned i=1+(cursor+k)%CLIENTS;
            if (!f[i+1].revents) continue;
            struct client *c=clients+i;
            RbdClientWin *w=&c->panel.win;
            if (c->next.size && !c->panel.awaiting && !c->panel.staged) {
                RbdWireHdr a;
                if (TEMP_FAILURE_RETRY(recv(w->sock,&a,sizeof a,MSG_PEEK|MSG_DONTWAIT))==sizeof a && a.op==RBD_OP_ACK) {
                    if (configure(c)) return LOST+i;
                    continue;
                }
            }
            if (i==APP_END && c->pidfd<0 && scan.plane && !c->panel.awaiting) {
                RbdWireHdr h;
                if (TEMP_FAILURE_RETRY(recv(w->sock,&h,sizeof h,MSG_PEEK|MSG_TRUNC|MSG_DONTWAIT))==sizeof h &&
                    h.op==RBD_OP_SCAN) {
                    if (scan_request(c)) return LOST+i;
                    cursor=i; after_client=1;
                    break;
                }
                if (scan.fb) return LOST+i;
            }
            int step=rbd_receive(&c->panel,c->front,w->width*4,w->size);
            if (step<0) return LOST+i;
            if (step) {
                // Native senders synchronously wait for release. Toolkits still alternate slots.
                if (i<=NATIVE_CLIENTS) w->back=0;
                cursor=i; after_client=1;
                if (w->epoch==2) event_notice(i,2);
                if (!c->next.size) c->deadline=0;
                if (headless) printf("frame %u %u\n",i,w->epoch);
                return COMMIT+i;
            }
        }
input:
        after_client=0;
        if (f[0].revents) {
            if (dim_due || dimmed) dim_due=millis()+DIM_DELAY;
            if (dimmed) { dimmed=0; return 206; }
            ssize_t n=TEMP_FAILURE_RETRY(recv(queue[0],data,cap,MSG_TRUNC));
            if (n>0 && !data[0]) {
                struct { unsigned marker,generation; RbdGameEvent e; } ev;
                if (n!=sizeof ev) return -1;
                memcpy(&ev,data,sizeof ev);
                if (capture_id && ev.generation==capture_id && seat_event(ev.e)) return LOST+APP_END;
                continue;
            }
            request=n>5 && n<=LINE && !memcmp(data,"drag ",5)?observed:0;
            observed=0;
            // Collapse adjacent positions only. Never consume the following button or key.
            for (int k=0;k<64 && n>8 && n<=LINE && !memcmp(data,"pointer ",8);k++) {
                uint8_t peek[LINE];
                ssize_t m=recv(queue[0],peek,sizeof peek,MSG_DONTWAIT|MSG_PEEK|MSG_TRUNC);
                if (m<=8 || m>LINE || memcmp(peek,"pointer ",8)) break;
                n=TEMP_FAILURE_RETRY(recv(queue[0],data,cap,MSG_TRUNC));
                if (n!=m) return -1;
            }
            return n>0 && n<=LINE?(int)n:-1;
        }
    }
}
