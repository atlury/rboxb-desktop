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
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
static pthread_t owner;
static int fail_join;
static int test_wait(sem_t *sem) {
    if (pthread_equal(owner,pthread_self()) && fail_join) { errno=EINVAL; return -1; }
    return sem_wait(sem);
}
#define sem_wait test_wait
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

static int source_fd;
static unsigned input_count;
static void observe(unsigned t,unsigned c,int v) {
    if (input_count==0) assert(!t && c==RBD_DIRECT && v==0);
    if (input_count==1) assert(t==2 && !c && v==-888);
    if (input_count==2) assert(!t && !c && !v);
    input_count++;
}
static void event(RbdClientWin *s,RbdGameEvent e) {
    struct { RbdWireHdr h; RbdGameEvent e; } packet={
        {RBD_PROTO_MAGIC,RBD_OP_SEAT,s->win_id,s->epoch,sizeof e},e};
    assert(send(s->sock,&packet,sizeof packet,0)==sizeof packet);
}
static VkResult fake_present(VkQueue q,const VkPresentInfoKHR *p) {
    assert(q && p);
    return BootstrapoXlibePresentDmaBuf(display,28,(GC)display,source_fd,640*480*4,640,480,2560,0)
       ?VK_ERROR_SURFACE_LOST_KHR:VK_SUCCESS;
}
static void receive_scan(RbdClientWin *s,int frame) {
    RbdWireHdr h;
    struct iovec v={&h,sizeof h};
    union { struct cmsghdr align; char bytes[CMSG_SPACE(sizeof(int))]; } c;
    struct msghdr m={.msg_iov=&v,.msg_iovlen=1,.msg_control=c.bytes,.msg_controllen=sizeof c.bytes};
    assert(recvmsg(s->sock,&m,MSG_CMSG_CLOEXEC)==sizeof h && !(m.msg_flags&(MSG_TRUNC|MSG_CTRUNC)));
    assert(h.op==RBD_OP_SCAN && h.epoch==++s->epoch && h.len==(frame?2560:0));
    struct cmsghdr *a=CMSG_FIRSTHDR(&m);
    if (frame) {
        assert(a && a->cmsg_len==CMSG_LEN(sizeof(int)) && a->cmsg_type==SCM_RIGHTS);
        int fd;
        memcpy(&fd,CMSG_DATA(a),sizeof fd);
        assert(fd>=0 && !close(fd));
    } else assert(!a);
}
static void *disable(void *arg) {
    RbdClientWin *s=arg;
    receive_scan(s,0);
    assert(!rbd_offer_release(s));
    return NULL;
}
static void empty_draw(void *arg) { (void)arg; }

static void loading_draw(void *arg) {
    assert(rbd_vc4_prepare(empty_draw,NULL)<0);
    VkSwapchainKHR chain1=(VkSwapchainKHR)arg;
    uint32_t i=3;
    VkPresentInfoKHR p={.swapchainCount=1,.pSwapchains=&chain1,.pImageIndices=&i};
    assert(rbd_vc4_acquired(chain1,i)==VK_SUCCESS);
    assert(rbd_vc4_present(fake_present,(VkQueue)arg,&p)==VK_SUCCESS);
}

static void overlap(RbdClientWin *s) {
    assert(!finish());
    if (win.pending) assert(!rbd_win_wait_release(&win,100));
    assert(rbd_vc4_prepare(NULL,NULL)<0 && rbd_vc4_prepare(empty_draw,NULL)<0);
    assert(!rbd_vc4_prepare(loading_draw,s));
    char none;
    assert(recv(s->sock,&none,1,MSG_DONTWAIT)<0 && errno==EAGAIN);
    assert(win.epoch==s->epoch && !win.pending && !displayed && !job.active);
    rbd_vc4_input(observe);
    event(s,(RbdGameEvent){0,RBD_DIRECT,0});
    event(s,(RbdGameEvent){2,0,-888});
    VkSwapchainKHR chain1=(VkSwapchainKHR)s;
    uint32_t i=0;
    VkPresentInfoKHR p={.swapchainCount=1,.pSwapchains=&chain1,.pImageIndices=&i};
    VkQueue q=(VkQueue)s;
    assert(rbd_vc4_present(fake_present,q,&p)!=VK_SUCCESS);
    assert(rbd_vc4_acquired(chain1,i)==VK_SUCCESS);
    assert(rbd_vc4_present(fake_present,q,&p)==VK_SUCCESS);
    receive_scan(s,1);
    assert(input_count==2 && displayed && win.pending);
    assert(rbd_vc4_acquired(chain1,i)!=VK_SUCCESS);
    assert(rbd_vc4_acquired(chain1,1)==VK_SUCCESS && win.pending);
    assert(rbd_vc4_present(fake_present,q,&p)!=VK_SUCCESS); // wrong index
    assert(!rbd_offer_release(s));
    i=1;
    assert(rbd_vc4_present(fake_present,q,&p)==VK_SUCCESS);
    receive_scan(s,1);
    assert(prior==0 && latest==1 && win.pending);
    assert(!rbd_offer_release(s));
    assert(rbd_vc4_acquired(chain1,0)==VK_SUCCESS && !win.pending);
    event(s,(RbdGameEvent){0,RBD_FREE,0});
    pthread_t t;
    assert(!pthread_create(&t,NULL,disable,s));
    assert(!rbd_vc4_pump() && !displayed && !win.pending && input_count==3);
    assert(!pthread_join(t,NULL));
    assert(begins==4 && ends==4); // direct path never entered CPU access

    // A late disable release must not expose the displayed image for writes.
    event(s,(RbdGameEvent){0,RBD_DIRECT,0});
    i=0;
    assert(rbd_vc4_present(fake_present,q,&p)==VK_SUCCESS);
    receive_scan(s,1);
    assert(!rbd_offer_release(s));
    assert(BootstrapoXlibeRetireDmaBuf(display,28,(GC)display)==BadAccess && errno==ETIMEDOUT);
    receive_scan(s,0);
    assert(displayed && win.pending && rbd_vc4_acquired(chain1,i)==VK_ERROR_SURFACE_LOST_KHR);
    assert(!rbd_offer_release(s));
    assert(!BootstrapoXlibeRetireDmaBuf(display,28,(GC)display));
    assert(!displayed && !win.pending && win.epoch==s->epoch);
}

int main(void) {
    owner=pthread_self();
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
        if (!i) {
            int held=job.fd;
            fail_join=1;
            assert(XFreeGC(display,gc)==BadAccess);
            assert(job.active && job.fd==held && win.size);
            fail_join=0;
        }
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
    source_fd=fd;
    overlap(&server);
    assert(begins==4 && ends==4);
    // A worker reporting a completed failed frame must still join.
    assert(!job.active && !displayed);
    job.active=1; job.result=BadAccess;
    assert(!sem_post(&job.done));
    assert(!XFreeGC(display,gc) && !win.size && !job.active);
    rbd_vc4_close();
    rbd_win_destroy(&server);
    munmap(image,size); close(fd); close(sock[0]); close(sock[1]);
}
