// Optional, game-side adapter for Bootstrapo VC4 app-server-xlibe WSI.
// One fixed BGRA8 window. The driver calls these hooks synchronously before
// returning the image to its swapchain. No display connection or Xlib linkage.
#define _GNU_SOURCE
#include "rbd_client.h"
#include "rbd_vc4.h"
#include <X11/Xlib.h>
#include <vulkan/vulkan_xlib.h>
#include <stdlib.h>
#include <errno.h>
#include <pthread.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <time.h>
#include <semaphore.h>
#include <unistd.h>
#include <string.h>
#ifdef __aarch64__
#include <arm_neon.h>
#endif

static RbdClientWin win;
static int64_t next;
static int hidden,focus,displayed,disabling,preparing;
// Optional one-frame overlap. The driver withholds the newest image.
// We additionally guard the preceding scanout until its flip has completed.
#define NO_IMAGE UINT32_MAX
static uint32_t acquired=NO_IMAGE,offered=NO_IMAGE,latest=NO_IMAGE,prior=NO_IMAGE;
static VkSwapchainKHR chain;
static RbdInputFn handler;
void rbd_vc4_input(RbdInputFn callback) {
    if (handler && focus) handler(RBD_FOCUS,RBD_FREE,0);
    handler=callback;
    if (handler && focus) handler(RBD_FOCUS,focus,0);
}
// VC4 reserves the last presented image until the next callback returns.
// A duplicated fd holds the allocation. Joining before that return also
// keeps the driver from reusing its contents during the CPU read.
static void *deliver(void *unused);
static struct { pthread_t thread; sem_t start,done; int fd,active,result; unsigned pitch; } job;

static int finish(void) {
    if (!job.active) return Success;
    if (TEMP_FAILURE_RETRY(sem_wait(&job.done))) return BadAccess;
    job.active=0;
    return job.result;
}

static void *attach(int fd) {
    struct timeval limit={5,0};
    if (win.size || fcntl(fd,F_SETFD,FD_CLOEXEC) ||
        setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&limit,sizeof limit) ||
        rbd_accept(&win,fd,640,480)) return NULL;
    if (sem_init(&job.start,0,0)) goto fail;
    if (sem_init(&job.done,0,0)) { sem_destroy(&job.start); goto fail; }
    if (pthread_create(&job.thread,NULL,deliver,NULL)) {
        sem_destroy(&job.done); sem_destroy(&job.start); goto fail;
    }
    acquired=offered=latest=prior=NO_IMAGE;
    chain=VK_NULL_HANDLE;
    hidden=focus=displayed=disabling=0; next=0;
    return &win;
fail:
    rbd_win_destroy(&win);
    return NULL;
}

static int owns(Display *d,Drawable id) { return d==(void *)&win && win.size && id==win.win_id; }
GC XCreateGC(Display *d,Drawable id,unsigned long mask,XGCValues *v) {
    (void)v;
    return owns(d,id) && !mask?(GC)&win:NULL;
}
// Call after a successful acquire and before recording or submitting any writes.
// The wait is only needed if the previous scanout is acquired unusually early.
VkResult rbd_vc4_acquired(VkSwapchainKHR swapchain,uint32_t image) {
    if (disabling || !swapchain || image==NO_IMAGE || acquired!=NO_IMAGE || !win.size ||
        (displayed && (swapchain!=chain || latest==NO_IMAGE || image==latest ||
         (win.pending && image==prior && rbd_win_wait_release(&win,2100)))))
        return VK_ERROR_SURFACE_LOST_KHR;
    chain=swapchain; acquired=image;
    return VK_SUCCESS;
}

VkResult rbd_vc4_present(PFN_vkQueuePresentKHR present,VkQueue queue,const VkPresentInfoKHR *p) {
    if (!present || !queue || !p || offered!=NO_IMAGE || p->swapchainCount!=1 || !p->pSwapchains || !p->pImageIndices ||
        p->pSwapchains[0]!=chain || acquired==NO_IMAGE || p->pImageIndices[0]!=acquired)
        return VK_ERROR_INITIALIZATION_FAILED;
    offered=acquired;
    VkResult rc=present(queue,p);
    if (preparing && rc!=VK_SUCCESS) preparing=-1;
    offered=acquired=NO_IMAGE;
    return rc;
}

// A disable request transfers no ownership until its own flip is acknowledged.
// Keep the image pinned on timeout and let retirement retry the same wait.
static int finish_disable(void) {
    if (rbd_win_wait_release(&win,2100)) return BadAccess;
    disabling=displayed=0;
    prior=latest=NO_IMAGE;
    return Success;
}

// The legacy entry point waits here on every flip. The guarded pair may
// render into another image while this one is queued. Never queue two flips.
static int scan_frame(int fd,unsigned pitch) {
    if (disabling) return fd<0?finish_disable():BadAccess;
    if ((win.pending && rbd_win_wait_release(&win,2100)) || win.epoch==UINT32_MAX) return BadAccess;
    RbdWireHdr h={RBD_PROTO_MAGIC,RBD_OP_SCAN,win.win_id,win.epoch+1,pitch};
    struct iovec io={&h,sizeof h};
    struct msghdr m={.msg_iov=&io,.msg_iovlen=1};
    union { struct cmsghdr align; char buf[CMSG_SPACE(sizeof(int))]; } ctrl={0};
    if (fd>=0) {
        m.msg_control=ctrl.buf; m.msg_controllen=sizeof ctrl.buf;
        struct cmsghdr *c=CMSG_FIRSTHDR(&m);
        c->cmsg_level=SOL_SOCKET; c->cmsg_type=SCM_RIGHTS; c->cmsg_len=CMSG_LEN(sizeof fd);
        memcpy(CMSG_DATA(c),&fd,sizeof fd);
    }
    if (TEMP_FAILURE_RETRY(sendmsg(win.sock,&m,MSG_DONTWAIT|MSG_NOSIGNAL))!=sizeof h) return BadAccess;
    win.epoch++; win.pending=1;
    if (fd<0) { disabling=1; return finish_disable(); }
    prior=latest;
    latest=offered;
    displayed=1;
    if (latest==NO_IMAGE && rbd_win_wait_release(&win,2100)) return BadAccess;
    return Success;
}

static int retire(void) {
    if (finish()!=Success) return BadAccess;
    return displayed?scan_frame(-1,0):Success;
}

int rbd_vc4_prepare(void (*draw)(void *),void *scene) {
    if (!draw || !win.size || preparing || acquired!=NO_IMAGE || offered!=NO_IMAGE ||
        retire()!=Success || rbd_vc4_pump()) return -1;
    preparing=1;
    draw(scene);
    int ok=preparing==2 && acquired==NO_IMAGE && win.size;
    preparing=0;
    return ok?0:-1;
}

void rbd_vc4_close(void) {
    // A failed wait can leave the worker using job.fd or a flip in flight.
    // Keep the adapter intact for a subsequent retirement attempt.
    if (!win.size) return;
    // A completed copy error belongs to the frame. Only an outstanding
    // wait or scanout still owns storage at teardown.
    (void)finish();
    if (job.active || (displayed && scan_frame(-1,0)!=Success)) return;
    rbd_vc4_input(NULL);
    focus=0;
    job.fd=-1;
    if (sem_post(&job.start) || pthread_join(job.thread,NULL)) abort();
    sem_destroy(&job.start); sem_destroy(&job.done);
    if (win.pending) (void)rbd_win_wait_release(&win,250);
    rbd_win_destroy(&win);
}

int XFreeGC(Display *d,GC gc) {
    if (d!=(void *)&win || gc!=(GC)&win || !win.size) return BadGC;
    rbd_vc4_close();
    return win.size?BadAccess:Success;
}

VkResult rbd_vc4_surface(int fd,VkInstance instance,PFN_vkGetInstanceProcAddr resolve,VkSurfaceKHR *surface) {
    const char *mode=getenv("BOOTSTRAPO_VC4_WSI");
    if (!surface || !instance || !resolve || !mode || strcmp(mode,"app-server-xlibe"))
        return VK_ERROR_INITIALIZATION_FAILED;
    *surface=VK_NULL_HANDLE;
    PFN_vkCreateXlibSurfaceKHR create=(PFN_vkCreateXlibSurfaceKHR)resolve(instance,"vkCreateXlibSurfaceKHR");
    if (!create) return VK_ERROR_EXTENSION_NOT_PRESENT;
    Display *d=attach(fd);
    if (!d) return VK_ERROR_INITIALIZATION_FAILED;
    VkXlibSurfaceCreateInfoKHR info={.sType=VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR,
                                     .dpy=d,.window=win.win_id};
    VkResult rc=create(instance,&info,NULL,surface);
    if (rc!=VK_SUCCESS) rbd_vc4_close();
    return rc;
}

Status XGetWindowAttributes(Display *d,Window id,XWindowAttributes *a) {
    if (!owns(d,id) || !a) return 0;
    *a=(XWindowAttributes){.width=win.width,.height=win.height};
    return 1;
}

int BootstrapoXlibeRetireDmaBuf(Display *d,Drawable id,GC gc) {
    if (!owns(d,id) || gc!=(GC)&win) return BadDrawable;
    acquired=NO_IMAGE;
    return retire();
}

static int sync_read(int fd,unsigned flags) {
    struct dma_buf_sync sync={.flags=DMA_BUF_SYNC_READ|flags};
    return TEMP_FAILURE_RETRY(ioctl(fd,DMA_BUF_IOCTL_SYNC,&sync));
}

int rbd_vc4_pump(void) {
    if (!win.size || finish()!=Success) return -1;
    for (int i=0;i<256;i++) {
        struct { RbdWireHdr h; char data[96]; } msg;
        ssize_t n=TEMP_FAILURE_RETRY(recv(win.sock,&msg,sizeof msg,MSG_DONTWAIT|MSG_TRUNC));
        if (n<0 && errno==EAGAIN) break;
        if (n<=(ssize_t)sizeof msg.h || n>(ssize_t)sizeof msg || msg.h.magic!=RBD_PROTO_MAGIC ||
            msg.h.win_id!=win.win_id || msg.h.len!=n-sizeof msg.h ||
            !msg.h.epoch || msg.h.epoch>win.epoch) return -1;
        if (msg.h.op==RBD_OP_SEAT) {
            RbdGameEvent e;
            if (msg.h.len!=sizeof e) return -1;
            memcpy(&e,msg.data,sizeof e);
            if (e.type==RBD_FOCUS) {
                if (e.code>RBD_DIRECT || e.value) return -1;
                focus=e.code;
            } else if (!focus || (e.type!=1 && e.type!=2)) return -1;
            if (handler) handler(e.type,e.code,e.value);
            continue;
        }
        if (msg.h.op!=RBD_OP_INPUT) return -1;
        if (msg.h.len==5 && !memcmp(msg.data,"close",5)) return -1;
        if (msg.h.len==4 && !memcmp(msg.data,"hide",4)) hidden=1;
        if (msg.h.len==4 && !memcmp(msg.data,"show",4)) hidden=0;
    }
    if (displayed && (disabling || hidden || focus!=RBD_DIRECT) && retire()!=Success) return -1;
    return 0;
}

static int ready(void) {
    if (rbd_vc4_pump()) return -1;
    if (hidden) return 0;
    if (focus==RBD_DIRECT) return 1;
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return -1;
    int64_t now=t.tv_sec*1000000000LL+t.tv_nsec;
    if (now<next) return 0;
    // Preserve phase across variable frame times. Never queue a burst after a stall.
    const int64_t period=1000000000/60;
    next=(now-next>=period?now:next)+period;
    return 1;
}

static int copy_frame(int fd,unsigned pitch) {
    unsigned w=win.width,h=win.height;
    size_t size=(size_t)pitch*h;
    uint8_t *src=mmap(NULL,size,PROT_READ,MAP_SHARED,fd,0);
    if (src==MAP_FAILED) return BadAlloc;
    int rc=sync_read(fd,DMA_BUF_SYNC_START);
    if (!rc) {
        uint8_t *dst=rbd_win_back_pixels(&win);
        for (unsigned y=0;y<h;y++,dst+=4*w) {
            const uint8_t *s=src+(size_t)y*pitch;
#ifdef __aarch64__
            // 640 pixels give 20 full blocks. Independent loads overlap VC4
            // read latency. Convert BGRA to opaque RGBA while still in registers.
            const uint8x16_t swap={2,1,0,3,6,5,4,7,10,9,8,11,14,13,12,15};
            const uint8x16_t alpha=vreinterpretq_u8_u32(vdupq_n_u32(0xff000000u));
            for (unsigned x=0;x<4*w;x+=128) {
                uint8x16_t v[8];
                for (unsigned k=0;k<8;k++) v[k]=vld1q_u8(s+x+k*16);
                for (unsigned k=0;k<8;k++) vst1q_u8(dst+x+k*16,vorrq_u8(alpha,vqtbl1q_u8(v[k],swap)));
            }
#else
            for (unsigned x=0;x<4*w;x+=4) {
                dst[x]=s[x+2]; dst[x+1]=s[x+1]; dst[x+2]=s[x]; dst[x+3]=255;
            }
#endif
        }
        rc=sync_read(fd,DMA_BUF_SYNC_END);
    }
    if (munmap(src,size) || rc) return BadAccess;
    if (win.pending && rbd_win_wait_release(&win,0)) return errno==ETIMEDOUT || errno==EINTR?Success:BadAccess;
    return rbd_win_commit(&win)?BadAccess:Success;
}

static void *deliver(void *unused) {
    (void)unused;
    while (!TEMP_FAILURE_RETRY(sem_wait(&job.start)) && job.fd>=0) {
        job.result=copy_frame(job.fd,job.pitch);
        close(job.fd);
        sem_post(&job.done);
    }
    return NULL;
}

int BootstrapoXlibePresentDmaBuf(Display *d,Drawable id,GC gc,int fd,size_t bytes,
                                unsigned w,unsigned h,unsigned pitch,int async) {
    if (!owns(d,id) || gc!=(GC)&win || fd<0 || async || w!=win.width || h!=win.height ||
        (displayed && latest!=NO_IMAGE && offered==NO_IMAGE) ||
        pitch<4*w || pitch%4 || h>bytes/pitch) return BadValue;
    if (preparing) {
        if (preparing!=1 || offered==NO_IMAGE) { preparing=-1; return BadAccess; }
        preparing=2;
        return Success;
    }
    int state=ready();
    if (state<=0) return state?BadDrawable:Success;
    if (focus==RBD_DIRECT) return scan_frame(fd,pitch);
    job.fd=fcntl(fd,F_DUPFD_CLOEXEC,3);
    if (job.fd<0) return BadAlloc;
    job.pitch=pitch;
    if (sem_post(&job.start)) {
        close(job.fd);
        return BadAlloc;
    }
    job.active=1;
    return Success;
}
