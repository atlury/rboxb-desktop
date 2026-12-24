#define _GNU_SOURCE
#include "rbd_client.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/memfd.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef F_SEAL_FUTURE_WRITE
#define F_SEAL_FUTURE_WRITE 0x0010
#endif

int rbd_send_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t off = 0;
    while (off < len) {
        ssize_t r = send(fd, p + off, len - off, MSG_NOSIGNAL);
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        if (r == 0) return -1;
        off += (size_t)r;
    }
    return 0;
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

int rbd_win_create(RbdClientWin *w, int sock, uint32_t win_id, uint32_t width, uint32_t height) {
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
    fds[2] = eventfd(0, EFD_CLOEXEC);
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
    do { r = sendmsg(sock, &msg, MSG_NOSIGNAL); } while (r < 0 && errno == EINTR);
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

uint8_t *rbd_win_back_pixels(RbdClientWin *w) {
    if (!w) return NULL;
    return w->pixels[w->back & 1U];
}

int rbd_win_publish_tree(RbdClientWin *w, const RbdNode *nodes, uint32_t count) {
    if (!w || !nodes || count == 0 || count > 64) return -1;
    RbdWireHdr hdr = { RBD_PROTO_MAGIC, RBD_OP_TREE, w->win_id, w->epoch, count * (uint32_t)sizeof(RbdNode) };
    if (rbd_send_all(w->sock, &hdr, sizeof(hdr)) != 0) return -1;
    return rbd_send_all(w->sock, nodes, hdr.len);
}

int rbd_win_commit(RbdClientWin *w) {
    if (!w) return -1;
    uint32_t slot = w->back & 1U;
    w->epoch++;
    RbdWireHdr hdr = { RBD_PROTO_MAGIC, RBD_OP_COMMIT, w->win_id, w->epoch, slot };
    w->back ^= 1U; // flip ping-pong back buffer so compositor scans committed slot untouched!
    return rbd_send_all(w->sock, &hdr, sizeof(hdr));
}

int rbd_win_wait_release(RbdClientWin *w) {
    if (!w || w->release_evfd < 0) return -1;
    uint64_t val = 0;
    ssize_t r;
    do { r = read(w->release_evfd, &val, sizeof(val)); } while (r < 0 && errno == EINTR);
    return (r == 8 && val > 0) ? 0 : -1;
}

int rbd_server_release(int release_evfd) {
    uint64_t one = 1;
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
    if (r != (ssize_t)sizeof(*hdr) || (msg.msg_flags & MSG_CTRUNC) || hdr->magic != RBD_PROTO_MAGIC) return -1;
    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
    if (!cmsg || cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SCM_RIGHTS || cmsg->cmsg_len != CMSG_LEN(sizeof(int) * 3)) return -1;
    memcpy(out_fds, CMSG_DATA(cmsg), sizeof(int) * 3);
    return 0;
}

int rbd_send_click(int sock, uint32_t win_id, const char *widget_name) {
    char name[32] = {0};
    if (widget_name) strncpy(name, widget_name, sizeof(name) - 1);
    RbdWireHdr hdr = { RBD_PROTO_MAGIC, RBD_OP_CLICK, win_id, 0, sizeof(name) };
    if (rbd_send_all(sock, &hdr, sizeof(hdr)) != 0) return -1;
    return rbd_send_all(sock, name, sizeof(name));
}
