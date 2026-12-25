// Run the actual adapter against a synthetic WSI caller and a padded linear buffer.
#define _GNU_SOURCE
#include <assert.h>
#include <stdarg.h>
#include <sys/ioctl.h>
#include <linux/dma-buf.h>
static int begins,ends;
static int test_ioctl(int fd,unsigned long request,...) {
    assert(fd>=0 && request==DMA_BUF_IOCTL_SYNC);
    va_list args;
    va_start(args,request);
    unsigned flags=va_arg(args,struct dma_buf_sync *)->flags;
    va_end(args);
    assert((flags&~DMA_BUF_SYNC_END)==DMA_BUF_SYNC_READ);
    if (flags&DMA_BUF_SYNC_END) ends++; else begins++;
    return 0;
}
#define ioctl test_ioctl
#include "../platform/client-abi/rbd_vc4.c"

static Display *display;
static VkResult create(VkInstance instance,const VkXlibSurfaceCreateInfoKHR *info,
                       const VkAllocationCallbacks *alloc,VkSurfaceKHR *surface) {
    assert(instance && !alloc && info->sType==VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR);
    assert(info->window==28 && !info->flags && !info->pNext);
    display=info->dpy;
    *surface=(VkSurfaceKHR)display;
    return VK_SUCCESS;
}
static PFN_vkVoidFunction lookup(VkInstance instance,const char *name) {
    assert(instance && !strcmp(name,"vkCreateXlibSurfaceKHR"));
    return (PFN_vkVoidFunction)create;
}

int main(void) {
    int sock[2];
    RbdClientWin server;
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,sock));
    assert(!rbd_offer(&server,sock[0],28,640,480));
    VkSurfaceKHR surface;
    assert(!setenv("BOOTSTRAPO_VC4_WSI","app-server-xlibe",1));
    assert(!rbd_vc4_surface(sock[1],(VkInstance)&server,lookup,&surface));
    GC gc=XCreateGC(display,28,0,NULL);
    enum { pitch=2624, size=480*pitch };
    int fd=memfd_create("test-image",MFD_CLOEXEC);
    assert(fd>=0 && !ftruncate(fd,size));
    uint8_t *image=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    assert(image!=MAP_FAILED);
    for (unsigned i=0;i<size;i++) image[i]=(i*71+i/pitch)%251;
    assert(BootstrapoXlibePresentDmaBuf(display,28,gc,fd,size,640,480,pitch,1)==BadValue);
    assert(BootstrapoXlibePresentDmaBuf(display,28,gc,fd,size-1,640,480,pitch,0)==BadValue);
    for (unsigned i=0;i<4;i++) {
        next=0; // deterministic tick
        assert(!BootstrapoXlibePresentDmaBuf(display,28,gc,fd,size,640,480,pitch,0));
        assert(!BootstrapoXlibeRetireDmaBuf(display,28,gc));
        if (i==1) { // Withheld release prevents a second commit.
            char ch;
            assert(recv(sock[0],&ch,1,MSG_DONTWAIT)<0 && errno==EAGAIN);
        } else {
            RbdWireHdr msg;
            assert(recv(sock[0],&msg,sizeof msg,MSG_TRUNC)==sizeof msg);
            assert(msg.op==RBD_OP_COMMIT && msg.epoch==++server.epoch && msg.len==server.back);
            for (unsigned y=0;y<480;y++) for (unsigned x=0;x<640;x++) {
                const uint8_t *s=image+y*pitch+4*x, *p=server.pixels[server.back]+4*(640*y+x);
                assert(p[0]==s[2] && p[1]==s[1] && p[2]==s[0] && p[3]==255);
            }
            server.back^=1;
        }
        if (i) assert(!rbd_offer_release(&server));
    }
    assert(begins==4 && ends==4 && !XFreeGC(display,gc));
    rbd_vc4_close();
    rbd_win_destroy(&server);
    munmap(image,size); close(fd); close(sock[0]); close(sock[1]);
}
