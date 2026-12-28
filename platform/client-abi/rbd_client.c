#define _GNU_SOURCE
#include "rbd_client.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <linux/memfd.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#ifndef F_SEAL_FUTURE_WRITE
#define F_SEAL_FUTURE_WRITE 0x0010
#endif

// The descriptor can be blocking or nonblocking. One absolute deadline
// also covers partial writes, interrupted waits and both packets of a tree.
static int64_t monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC,&ts)) return -1;
    return ts.tv_sec*1000+ts.tv_nsec/1000000;
}

static int send_until(int fd,const void *buf,size_t len,int64_t start) {
    size_t off=0;
    if (start<0) return -1;
    while (off<len) {
        int64_t now=monotonic_ms();
        if (now<0) break;
        int64_t left=2000-(now-start);
        if (left<=0) { errno=ETIMEDOUT; break; }
        ssize_t n=send(fd,(const uint8_t *)buf+off,len-off,MSG_NOSIGNAL|MSG_DONTWAIT);
        if (n>0) { off+=(size_t)n; continue; }
        if (!n) { errno=EPIPE; break; }
        if (errno==EINTR) continue;
        if (errno!=EAGAIN && errno!=EWOULDBLOCK) break;
        struct pollfd p={fd,POLLOUT,0};
        int rc=poll(&p,1,(int)left);
        if (rc<0 && errno!=EINTR) break;
        if (!rc) { errno=ETIMEDOUT; break; }
    }
    if (off==len) return 0;
    if (off) shutdown(fd,SHUT_RDWR); // A partial stream header cannot be retried.
    return -1;
}

// Once the header is delivered the peer expects a payload, even if
// the second packet never writes a byte. Retire the channel on failure.
static int send_pair(int fd, const RbdWireHdr *hdr, const void *payload) {
    int64_t start=monotonic_ms();
    if (send_until(fd,hdr,sizeof *hdr,start)) return -1;
    if (!send_until(fd,payload,hdr->len,start)) return 0;
    int err=errno;
    shutdown(fd,SHUT_RDWR);
    errno=err;
    return -1;
}

int rbd_send_all(int fd, const void *buf, size_t len) {
    return send_until(fd,buf,len,monotonic_ms());
}

int rbd_recv_all(int fd, void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    size_t off = 0;
    while (off < len) {
        ssize_t r = recv(fd, p + off, len - off, 0);
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        if (r == 0) return -1;
        off += (size_t)r;
    }
    return 0;
}

int rbd_recv_hdr(int sock, RbdWireHdr *hdr) {
    if (rbd_recv_all(sock, hdr, sizeof(*hdr)) != 0) return -1;
    if (hdr->magic != RBD_PROTO_MAGIC) return -1;
    return 0;
}

static int make_sealed_memfd(size_t sz, uint8_t **out_map) {
    int mfd = memfd_create("rbd-toolkit-shm", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (mfd < 0) return -1;
    if (ftruncate(mfd, (off_t)sz) != 0) { close(mfd); return -1; }
    uint8_t *map = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, 0);
    if (map == MAP_FAILED) { close(mfd); return -1; }
    // Lock resize AND prevent any further seal tampering (F_SEAL_SEAL)!
    int seals = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL;
    if (fcntl(mfd, F_ADD_SEALS, seals) != 0) { munmap(map, sz); close(mfd); return -1; }
    *out_map = map;
    return mfd;
}

static int create(RbdClientWin *w, int sock, uint32_t win_id, uint32_t width, uint32_t height, int offer) {
    if (!w || width == 0 || height == 0 || width > 8192 || height > 8192) return -1;
    memset(w, 0, sizeof(*w));
    w->memfd[0] = -1; w->memfd[1] = -1; w->release_evfd = -1;
    size_t sz = (size_t)width * height * 4;
    uint8_t *maps[2] = { NULL, NULL };
    int fds[3] = { -1, -1, -1 };
    fds[0] = make_sealed_memfd(sz, &maps[0]);
    if (fds[0] < 0) return -1;
    fds[1] = make_sealed_memfd(sz, &maps[1]);
    if (fds[1] < 0) { munmap(maps[0], sz); close(fds[0]); return -1; }
    int channel[2]={-1,-1};
    if (offer) {
        if (!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_NONBLOCK|SOCK_CLOEXEC,0,channel))
            fds[2]=channel[1];
        if (fds[2]>=0 && (shutdown(channel[0],SHUT_RD) || shutdown(channel[1],SHUT_WR))) {
            close(channel[0]); close(channel[1]); fds[2]=-1;
        }
    } else fds[2] = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (fds[2] < 0) {
        munmap(maps[0], sz); close(fds[0]);
        munmap(maps[1], sz); close(fds[1]);
        return -1;
    }

    RbdWireHdr hdr = { RBD_PROTO_MAGIC, RBD_OP_ATTACH, win_id, 1, (uint32_t)sz };
    struct iovec iov = { .iov_base = &hdr, .iov_len = sizeof(hdr) };
    union { char buf[CMSG_SPACE(sizeof(int) * 3)]; struct cmsghdr align; } u;
    memset(&u, 0, sizeof(u));
    struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = u.buf, .msg_controllen = sizeof(u.buf) };
    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
    cmsg->cmsg_level = SOL_SOCKET;
    cmsg->cmsg_type = SCM_RIGHTS;
    cmsg->cmsg_len = CMSG_LEN(sizeof(int) * 3);
    memcpy(CMSG_DATA(cmsg), fds, sizeof(fds));
    ssize_t r;
    do { r = sendmsg(sock, &msg, MSG_NOSIGNAL | MSG_DONTWAIT); } while (r < 0 && errno == EINTR);
    if (offer) { close(fds[2]); fds[2]=channel[0]; }
    if (r != (ssize_t)sizeof(hdr)) {
        munmap(maps[0], sz); close(fds[0]);
        munmap(maps[1], sz); close(fds[1]);
        close(fds[2]);
        return -1;
    }

    w->sock = sock;
    w->memfd[0] = fds[0]; w->memfd[1] = fds[1];
    w->pixels[0] = maps[0]; w->pixels[1] = maps[1];
    w->release_evfd = fds[2];
    w->back = 0; w->size = sz;
    w->win_id = win_id; w->width = width; w->height = height; w->epoch = 1;
    return 0;
}

int rbd_win_create(RbdClientWin *w, int sock, uint32_t id, uint32_t width, uint32_t height) {
    return create(w,sock,id,width,height,0);
}

int rbd_offer(RbdClientWin *w, int sock, uint32_t id, uint32_t width, uint32_t height) {
    return create(w,sock,id,width,height,1);
}

int rbd_accept(RbdClientWin *w, int sock, uint32_t width, uint32_t height) {
    RbdWireHdr h;
    int fds[3];
    int type;
    socklen_t n=sizeof type;
    if (!w || !width || width>8192 || !height || height>8192 ||
        getsockopt(sock,SOL_SOCKET,SO_TYPE,&type,&n) || n!=sizeof type || type!=SOCK_SEQPACKET ||
        rbd_recv_attach_dbl(sock,&h,fds)) return -1;
    *w=(RbdClientWin){.sock=sock,.win_id=h.win_id,.width=width,.height=height,.epoch=h.epoch,
        .memfd={fds[0],fds[1]},.release_evfd=fds[2],.packet_release=1,.size=h.len};
    if (h.len!=width*height*4 || !h.win_id || h.epoch!=1 ||
        getsockopt(fds[2],SOL_SOCKET,SO_TYPE,&type,&n) || n!=sizeof type || type!=SOCK_SEQPACKET) goto fail;
    struct stat st[2];
    int required=F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_SEAL;
    for (int i=0;i<2;i++) {
        int seals=fcntl(fds[i],F_GET_SEALS);
        if (seals<0 || (seals&required)!=required || syscall(SYS_fstat,fds[i],&st[i]) ||
            !S_ISREG(st[i].st_mode) || st[i].st_size!=h.len) goto fail;
    }
    if (st[0].st_dev==st[1].st_dev && st[0].st_ino==st[1].st_ino) goto fail;
    for (int i=0;i<2;i++) {
        w->pixels[i]=mmap(NULL,h.len,PROT_READ|PROT_WRITE,MAP_SHARED,fds[i],0);
        if (w->pixels[i]==MAP_FAILED) goto fail;
    }
    return 0;
fail:
    rbd_win_destroy(w);
    return -1;
}

uint8_t *rbd_win_back_pixels(RbdClientWin *w) {
    if (!w) return NULL;
    return w->pixels[w->back & 1U];
}

int rbd_win_publish_tree(RbdClientWin *w, const RbdNode *nodes, uint32_t count) {
    if (!w || !nodes || count == 0 || count > PANEL_NODES) return -1;
    RbdWireHdr hdr = { RBD_PROTO_MAGIC, RBD_OP_TREE, w->win_id, w->epoch, count * (uint32_t)sizeof(RbdNode) };
    return send_pair(w->sock,&hdr,nodes);
}

int rbd_win_commit(RbdClientWin *w) {
    if (!w || !w->size || w->pending || w->epoch == UINT32_MAX) return -1;
    RbdWireHdr hdr = { RBD_PROTO_MAGIC, RBD_OP_COMMIT, w->win_id, w->epoch + 1, w->back };
    if (rbd_send_all(w->sock,&hdr,sizeof hdr)) return -1;
    w->pending = 1;
    w->epoch++;
    w->back ^= 1U;
    return 0;
}

// Only private input from an observed epoch can close the viewer.
int rbd_win_close_requested(RbdClientWin *w) {
    struct { RbdWireHdr h; char text[5]; } msg;
    ssize_t n=recv(w->sock,&msg,sizeof msg,MSG_DONTWAIT|MSG_TRUNC);
    if (n<0) return (errno==EINTR || errno==EAGAIN || errno==EWOULDBLOCK)?0:-1;
    if (!n) { errno=EPIPE; return -1; }
    return n==sizeof msg.h+5 && msg.h.magic==RBD_PROTO_MAGIC && msg.h.op==RBD_OP_INPUT &&
        msg.h.win_id==w->win_id && msg.h.epoch && msg.h.epoch<=w->epoch &&
        msg.h.len==5 && !memcmp(msg.text,"close",5);
}

// Low word must be exactly one, so a batch of releases cannot free a new slot.
static uint64_t release_value(uint32_t epoch) { return ((uint64_t)epoch << 32) | 1; }

int rbd_win_wait_release(RbdClientWin *w, int timeout_ms) {
    if (!w || !w->pending || timeout_ms < 0) { errno = EINVAL; return -1; }
    struct pollfd fds[] = {{ w->release_evfd, POLLIN, 0 }, { w->sock, POLLRDHUP, 0 }};
    int64_t start=monotonic_ms();
    if (start<0) return -1;
    uint64_t val;
    ssize_t got;
    for (int left=timeout_ms;;) {
        int n=poll(fds,2,left);
        if (!n) { errno=ETIMEDOUT; return -1; }
        if (n>0) {
            if (!(fds[0].revents&POLLIN)) { errno=EPIPE; return -1; }
            got=w->packet_release?recv(w->release_evfd,&val,sizeof val,MSG_TRUNC|MSG_DONTWAIT)
                                 :read(w->release_evfd,&val,sizeof val);
            if (got>=0) break;
        }
        if (errno!=EINTR && errno!=EAGAIN) return -1;
        int64_t t=monotonic_ms();
        if (t<start || t-start>=timeout_ms) { errno=ETIMEDOUT; return -1; }
        left=timeout_ms-(int)(t-start);
    }
    if (got!=sizeof val || val!=release_value(w->epoch)) { errno = EPROTO; return -1; }
    w->pending = 0;
    return 0;
}

int rbd_offer_release(RbdClientWin *w) {
    uint64_t value=release_value(w->epoch);
    return TEMP_FAILURE_RETRY(send(w->release_evfd,&value,sizeof value,MSG_NOSIGNAL|MSG_DONTWAIT))==sizeof value?0:-1;
}

int rbd_server_release(int release_evfd, uint32_t epoch) {
    uint64_t one = release_value(epoch);
    ssize_t r;
    do { r = write(release_evfd, &one, sizeof(one)); } while (r < 0 && errno == EINTR);
    return (r == 8) ? 0 : -1;
}

void rbd_win_destroy(RbdClientWin *w) {
    if (!w) return;
    for (int i = 0; i < 2; i++) {
        if (w->pixels[i] && w->pixels[i] != MAP_FAILED && w->size > 0) munmap(w->pixels[i], w->size);
        if (w->memfd[i] >= 0) close(w->memfd[i]);
    }
    if (w->release_evfd >= 0) close(w->release_evfd);
    memset(w, 0, sizeof(*w));
    w->memfd[0] = -1; w->memfd[1] = -1; w->release_evfd = -1;
}

int rbd_recv_attach_dbl(int sock, RbdWireHdr *hdr, int out_fds[3]) {
    out_fds[0] = -1; out_fds[1] = -1; out_fds[2] = -1;
    struct iovec iov = { .iov_base = hdr, .iov_len = sizeof(*hdr) };
    union { char buf[CMSG_SPACE(sizeof(int) * 3)]; struct cmsghdr align; } u;
    memset(&u, 0, sizeof(u));
    struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = u.buf, .msg_controllen = sizeof(u.buf) };
    ssize_t r;
    do { r = recvmsg(sock, &msg, MSG_CMSG_CLOEXEC); } while (r < 0 && errno == EINTR);
    if (r < 0) return -1;
    struct cmsghdr *first=CMSG_FIRSTHDR(&msg);
    if (r==sizeof *hdr && !(msg.msg_flags&(MSG_CTRUNC|MSG_TRUNC)) &&
        hdr->magic==RBD_PROTO_MAGIC && hdr->op==RBD_OP_ATTACH && first &&
        first->cmsg_level==SOL_SOCKET && first->cmsg_type==SCM_RIGHTS &&
        first->cmsg_len==CMSG_LEN(sizeof(int)*3) && !CMSG_NXTHDR(&msg,first)) {
        memcpy(out_fds,CMSG_DATA(first),sizeof(int)*3);
        return 0;
    }
    for (struct cmsghdr *c=first;c;c=CMSG_NXTHDR(&msg,c)) {
        if (c->cmsg_len<CMSG_LEN(0) || c->cmsg_len>(size_t)(u.buf+msg.msg_controllen-(char *)c)) break;
        if (c->cmsg_level==SOL_SOCKET && c->cmsg_type==SCM_RIGHTS)
            for (size_t i=0;i<(c->cmsg_len-CMSG_LEN(0))/sizeof(int);i++) {
                int fd;
                memcpy(&fd,CMSG_DATA(c)+i*sizeof fd,sizeof fd);
                close(fd);
            }
    }
    return -1;
}

int rbd_send_click(int sock, uint32_t win_id, uint32_t epoch, const char *widget_name) {
    char name[32] = {0};
    if (!epoch || !widget_name || !*widget_name || strlen(widget_name)>=sizeof name) return -1;
    strcpy(name,widget_name);
    RbdWireHdr hdr = { RBD_PROTO_MAGIC, RBD_OP_CLICK, win_id, epoch, sizeof(name) };
    return send_pair(sock,&hdr,name);
}
