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
static int hidden;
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
    hidden=0; next=0;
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
void rbd_vc4_close(void) {
    if (!win.size) return;
    (void)finish();
    job.fd=-1;
    if (sem_post(&job.start) || pthread_join(job.thread,NULL)) abort();
    sem_destroy(&job.start); sem_destroy(&job.done);
    if (win.pending) (void)rbd_win_wait_release(&win,250);
    rbd_win_destroy(&win);
}

int XFreeGC(Display *d,GC gc) {
    if (d!=(void *)&win || gc!=(GC)&win || !win.size) return BadGC;
    rbd_vc4_close();
    return Success;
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
    return owns(d,id) && gc==(GC)&win?finish():BadDrawable;
}

static int sync_read(int fd,unsigned flags) {
    struct dma_buf_sync sync={.flags=DMA_BUF_SYNC_READ|flags};
    return TEMP_FAILURE_RETRY(ioctl(fd,DMA_BUF_IOCTL_SYNC,&sync));
}

static int ready(void) {
    for (int i=0;i<8;i++) {
        struct { RbdWireHdr h; char data[96]; } msg;
        ssize_t n=TEMP_FAILURE_RETRY(recv(win.sock,&msg,sizeof msg,MSG_DONTWAIT|MSG_TRUNC));
        if (n<0 && errno==EAGAIN) break;
        if (n<=(ssize_t)sizeof msg.h || n>(ssize_t)sizeof msg || msg.h.magic!=RBD_PROTO_MAGIC ||
            msg.h.win_id!=win.win_id || msg.h.op!=RBD_OP_INPUT || msg.h.len!=n-sizeof msg.h ||
            !msg.h.epoch || msg.h.epoch>win.epoch) return -1;
        if (msg.h.len==5 && !memcmp(msg.data,"close",5)) return -1;
        if (msg.h.len==4 && !memcmp(msg.data,"hide",4)) hidden=1;
        if (msg.h.len==4 && !memcmp(msg.data,"show",4)) hidden=0;
    }
    if (hidden) return 0;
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
    if (finish()!=Success) return BadAccess;
    if (!owns(d,id) || gc!=(GC)&win || fd<0 || async || w!=win.width || h!=win.height ||
        pitch<4*w || pitch%4 || h>bytes/pitch) return BadValue;
    int state=ready();
    if (state<=0) return state?BadDrawable:Success;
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
