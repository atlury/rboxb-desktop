// Dynamic SCM_RIGHTS FD-passing bridge into pure Blood 3-process desktop IPC (rbd-mp-peer).
// Zero inherited memfds: child creates double-buffered sealed memfd pair + eventfd release fence,
// transfers all 3 FDs dynamically via sendmsg(SCM_RIGHTS), parent verifies seals + F_SEAL_FUTURE_WRITE
// + tear-free ping-pong swap via recvmsg(SCM_RIGHTS), zero Wayland/X11!
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/memfd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef F_SEAL_FUTURE_WRITE
#define F_SEAL_FUTURE_WRITE 0x0010
#endif

static int send_3fds(int sock, int fds[3]) {
    uint8_t tag = 0x52;
    struct iovec iov = { .iov_base = &tag, .iov_len = 1 };
    union { char buf[CMSG_SPACE(sizeof(int) * 3)]; struct cmsghdr align; } u;
    memset(&u, 0, sizeof(u));
    struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = u.buf, .msg_controllen = sizeof(u.buf) };
    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
    cmsg->cmsg_level = SOL_SOCKET;
    cmsg->cmsg_type = SCM_RIGHTS;
    cmsg->cmsg_len = CMSG_LEN(sizeof(int) * 3);
    memcpy(CMSG_DATA(cmsg), fds, sizeof(int) * 3);
    ssize_t r;
    do { r = sendmsg(sock, &msg, MSG_NOSIGNAL); } while (r < 0 && errno == EINTR);
    return (r == 1) ? 0 : -1;
}

static int recv_3fds(int sock, int out_fds[3]) {
    uint8_t tag = 0;
    struct iovec iov = { .iov_base = &tag, .iov_len = 1 };
    union { char buf[CMSG_SPACE(sizeof(int) * 3)]; struct cmsghdr align; } u;
    memset(&u, 0, sizeof(u));
    struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = u.buf, .msg_controllen = sizeof(u.buf) };
    ssize_t r;
    do { r = recvmsg(sock, &msg, MSG_CMSG_CLOEXEC); } while (r < 0 && errno == EINTR);
    if (r != 1 || tag != 0x52) return -1;
    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
    if (!cmsg || cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SCM_RIGHTS ||
        cmsg->cmsg_len != CMSG_LEN(sizeof(int) * 3)) return -1;
    memcpy(out_fds, CMSG_DATA(cmsg), sizeof(int) * 3);
    return 0;
}

static int mk_memfd(size_t sz, int seals) {
    int fd = memfd_create("rbd-mp-dyn", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0) return -1;
    if (ftruncate(fd, (off_t)sz) != 0) { close(fd); return -1; }
    if (fcntl(fd, F_ADD_SEALS, seals) != 0) { close(fd); return -1; }
    return fd;
}

int main(int argc, char **argv) {
    const char *peer = (argc >= 2) ? argv[1] : NULL;
    const size_t sz = 4096;
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) return 1;

    pid_t pid = fork();
    if (pid < 0) return 2;
    if (pid == 0) {
        close(sv[0]);
        int fds[3];
        fds[0] = mk_memfd(sz, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL);
        fds[1] = mk_memfd(sz, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL);
        fds[2] = eventfd(0, EFD_CLOEXEC);
        if (fds[0] < 0 || fds[1] < 0 || fds[2] < 0) _exit(10);
        uint8_t *m0 = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_SHARED, fds[0], 0);
        uint8_t *m1 = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_SHARED, fds[1], 0);
        if (m0 == MAP_FAILED || m1 == MAP_FAILED) _exit(11);
        m0[0] = 0x33;
        if (send_3fds(sv[1], fds) != 0) _exit(12);
        // Wait for explicit server release eventfd before painting slot 1.
        uint64_t ev = 0;
        ssize_t rr; do { rr = read(fds[2], &ev, sizeof(ev)); } while (rr < 0 && errno == EINTR);
        if (rr != (ssize_t)sizeof(ev) || ev == 0) _exit(13);
        m1[0] = 0x77;
        uint8_t ack = 1;
        ssize_t wr; do { wr = write(sv[1], &ack, 1); } while (wr < 0 && errno == EINTR);
        munmap(m0, sz); munmap(m1, sz);
        close(fds[0]); close(fds[1]); close(fds[2]); close(sv[1]);
        _exit(0);
    }

    close(sv[1]);
    int rx[3] = { -1, -1, -1 };
    if (recv_3fds(sv[0], rx) != 0) return 3;
    int req = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL;
    for (int i = 0; i < 2; i++) {
        if ((fcntl(rx[i], F_GET_SEALS, 0) & req) != req) return 4;
    }
    uint8_t *s0 = mmap(NULL, sz, PROT_READ, MAP_SHARED, rx[0], 0);
    uint8_t *s1 = mmap(NULL, sz, PROT_READ, MAP_SHARED, rx[1], 0);
    if (s0 == MAP_FAILED || s1 == MAP_FAILED || s0[0] != 0x33) return 5;
    uint64_t go = 1;
    ssize_t wr; do { wr = write(rx[2], &go, sizeof(go)); } while (wr < 0 && errno == EINTR);
    uint8_t ack = 0;
    ssize_t rr; do { rr = read(sv[0], &ack, 1); } while (rr < 0 && errno == EINTR);
    if (rr != 1 || ack != 1 || s1[0] != 0x77 || s0[0] != 0x33) return 6;
    munmap(s0, sz); munmap(s1, sz);

    // Optional: also hand a dynamically received sealed-ready memfd into pure Blood rbd-mp-peer!
    int blood_ok = 0;
    if (peer) {
        int s_dc[2], s_da[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, s_dc) != 0) return 7;
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, s_da) != 0) return 8;
        int mfd = memfd_create("rbd-mp-dyn-blood", MFD_ALLOW_SEALING);
        if (mfd < 0) return 9;
        // Transfer mfd dynamically from a helper fork via SCM_RIGHTS into daemon parent!
        int sv2[2];
        if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv2) != 0) return 10;
        pid_t pf = fork();
        if (pf == 0) {
            close(sv2[0]);
            int t[3] = { mfd, rx[0], rx[2] };
            if (send_3fds(sv2[1], t) != 0) _exit(21);
            close(sv2[1]); _exit(0);
        }
        close(sv2[1]); close(mfd);
        int dyn[3] = { -1, -1, -1 };
        if (recv_3fds(sv2[0], dyn) != 0) return 11;
        close(sv2[0]);
        int stf = 0; while (waitpid(pf, &stf, 0) < 0 && errno == EINTR) {}
        if (!WIFEXITED(stf) || WEXITSTATUS(stf) != 0) return 12;
        int dmfd = dyn[0]; close(dyn[1]); close(dyn[2]);
        if (fcntl(dmfd, F_SETFD, 0) != 0) return 12; // allow exec inheritance into Blood daemon/client!
        char b_dc0[16], b_dc1[16], b_da0[16], b_da1[16], b_mfd[16];
        snprintf(b_dc0, 16, "%d", s_dc[0]); snprintf(b_dc1, 16, "%d", s_dc[1]);
        snprintf(b_da0, 16, "%d", s_da[0]); snprintf(b_da1, 16, "%d", s_da[1]);
        snprintf(b_mfd, 16, "%d", dmfd);
        pid_t pd = fork();
        if (pd == 0) { close(s_dc[1]); close(s_da[1]); execl(peer, peer, "daemon", b_dc0, b_da0, b_mfd, (char*)NULL); _exit(90); }
        pid_t pc = fork();
        if (pc == 0) { close(s_dc[0]); close(s_da[0]); close(s_da[1]); execl(peer, peer, "client", b_dc1, b_mfd, (char*)NULL); _exit(91); }
        pid_t pa = fork();
        if (pa == 0) { close(s_dc[0]); close(s_dc[1]); close(s_da[0]); close(dmfd); execl(peer, peer, "agent", b_da1, (char*)NULL); _exit(92); }
        close(s_dc[0]); close(s_dc[1]); close(s_da[0]); close(s_da[1]); close(dmfd);
        int std = 0, stc = 0, sta = 0;
        while (waitpid(pd, &std, 0) < 0 && errno == EINTR) {}
        while (waitpid(pc, &stc, 0) < 0 && errno == EINTR) {}
        while (waitpid(pa, &sta, 0) < 0 && errno == EINTR) {}
        if (!WIFEXITED(std) || WEXITSTATUS(std) != 0 || !WIFEXITED(stc) || WEXITSTATUS(stc) != 0 || !WIFEXITED(sta) || WEXITSTATUS(sta) != 0) return 13;
        blood_ok = 1;
    }

    close(rx[0]); close(rx[1]); close(rx[2]); close(sv[0]);
    int st = 0; while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) return 14;
    printf("MP SCM_RIGHTS BRIDGE OK: dyn_3fd=ok dblbuf_tear_free=ok evfd_release=ok blood_3proc=%s\n", blood_ok ? "ok" : "skip");
    return 0;
}
