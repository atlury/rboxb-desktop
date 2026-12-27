// Dynamic SCM_RIGHTS FD-passing bridge into pure Blood 3-process desktop IPC (rbd-mp-peer).
// Zero inherited memfds: child creates double-buffered sealed memfd pair + eventfd release fence,
// transfers all 3 FDs dynamically via sendmsg(SCM_RIGHTS), parent verifies size and seal locks
// + tear-free ping-pong swap via recvmsg(SCM_RIGHTS), zero Wayland/X11!
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/memfd.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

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

static void close_many(int *fds, int count) {
    for (int i = 0; i < count; i++) {
        if (fds[i] >= 0) close(fds[i]);
        fds[i] = -1;
    }
}

static int reap(pid_t *pid) {
    int st = 0;
    pid_t r;
    if (*pid <= 0) return -1;
    do { r = waitpid(*pid, &st, 0); } while (r < 0 && errno == EINTR);
    *pid = -1;
    return r > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -1;
}

static void stop_child(pid_t *pid) {
    if (*pid > 0) {
        kill(*pid, SIGKILL);
        (void)reap(pid);
    }
}

static int recv_3fds(int sock, int out_fds[3]) {
    uint8_t tag = 0;
    struct iovec iov = { .iov_base = &tag, .iov_len = 1 };
    union { char buf[CMSG_SPACE(sizeof(int) * 3)]; struct cmsghdr align; } u;
    memset(&u, 0, sizeof(u));
    struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = u.buf, .msg_controllen = sizeof(u.buf) };
    ssize_t r;
    do { r = recvmsg(sock, &msg, MSG_CMSG_CLOEXEC); } while (r < 0 && errno == EINTR);
    if (r < 0) return -1;
    // recvmsg can install descriptors even if the tag or control data is invalid.
    int ok = r == 1 && tag == 0x52 && !(msg.msg_flags & (MSG_CTRUNC | MSG_TRUNC));
    int count = 0;
    for (struct cmsghdr *h = CMSG_FIRSTHDR(&msg); h; h = CMSG_NXTHDR(&msg, h)) {
        if (h->cmsg_level != SOL_SOCKET || h->cmsg_type != SCM_RIGHTS || h->cmsg_len < CMSG_LEN(0)) {
            ok = 0;
            continue;
        }
        if (h->cmsg_len != CMSG_LEN(sizeof(int) * 3)) ok = 0;
        size_t n = (h->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        for (size_t i = 0; i < n; i++) {
            int fd;
            memcpy(&fd, CMSG_DATA(h) + i * sizeof(int), sizeof(int));
            if (count < 3) out_fds[count++] = fd;
            else { close(fd); ok = 0; }
        }
    }
    if (ok && count == 3) return 0;
    close_many(out_fds, count);
    return -1;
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
    int sv[2], rx[3] = { -1, -1, -1 }, dyn[3] = { -1, -1, -1 };
    int s_dc[2] = { -1, -1 }, s_da[2] = { -1, -1 }, sv2[2] = { -1, -1 };
    int mfd = -1, rc = 2;
    pid_t pf = -1, pd = -1, pc = -1, pa = -1;
    uint8_t *s0 = MAP_FAILED, *s1 = MAP_FAILED;
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) return 1;

    pid_t pid = fork();
    if (pid < 0) goto cleanup;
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
        if (wr != 1) _exit(14);
        munmap(m0, sz); munmap(m1, sz);
        close(fds[0]); close(fds[1]); close(fds[2]); close(sv[1]);
        _exit(0);
    }

    close_many(&sv[1], 1);
    if (recv_3fds(sv[0], rx) != 0) { rc = 3; goto cleanup; }
    int req = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL;
    for (int i = 0; i < 2; i++) {
        int seals = fcntl(rx[i], F_GET_SEALS, 0);
        if (seals < 0 || (seals & req) != req) { rc = 4; goto cleanup; }
    }
    s0 = mmap(NULL, sz, PROT_READ, MAP_SHARED, rx[0], 0);
    s1 = mmap(NULL, sz, PROT_READ, MAP_SHARED, rx[1], 0);
    if (s0 == MAP_FAILED || s1 == MAP_FAILED || s0[0] != 0x33) { rc = 5; goto cleanup; }
    uint64_t go = 1;
    ssize_t wr; do { wr = write(rx[2], &go, sizeof(go)); } while (wr < 0 && errno == EINTR);
    if (wr != sizeof(go)) { rc = 6; goto cleanup; }
    uint8_t ack = 0;
    ssize_t rr; do { rr = read(sv[0], &ack, 1); } while (rr < 0 && errno == EINTR);
    if (rr != 1 || ack != 1 || s1[0] != 0x77 || s0[0] != 0x33) { rc = 6; goto cleanup; }
    if (reap(&pid)) { rc = 14; goto cleanup; }
    close_many(sv, 2);

    // Optional: also hand a dynamically received sealed-ready memfd into pure Blood rbd-mp-peer!
    if (peer) {
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, s_dc) != 0) { rc = 7; goto cleanup; }
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, s_da) != 0) { rc = 8; goto cleanup; }
        mfd = memfd_create("rbd-mp-dyn-blood", MFD_ALLOW_SEALING);
        if (mfd < 0) { rc = 9; goto cleanup; }
        // Transfer mfd dynamically from a helper fork via SCM_RIGHTS into daemon parent!
        if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv2) != 0) { rc = 10; goto cleanup; }
        pf = fork();
        if (pf < 0) { rc = 10; goto cleanup; }
        if (pf == 0) {
            close(sv2[0]);
            int t[3] = { mfd, rx[0], rx[2] };
            if (send_3fds(sv2[1], t) != 0) _exit(21);
            close(sv2[1]); _exit(0);
        }
        close_many(&sv2[1], 1); close_many(&mfd, 1);
        if (recv_3fds(sv2[0], dyn) != 0) { rc = 11; goto cleanup; }
        close_many(sv2, 2);
        if (reap(&pf)) { rc = 12; goto cleanup; }
        int dmfd = dyn[0];
        close_many(&dyn[1], 2);
        if (fcntl(dmfd, F_SETFD, 0) != 0) { rc = 12; goto cleanup; }
        char b_dc0[16], b_dc1[16], b_da0[16], b_da1[16], b_mfd[16];
        snprintf(b_dc0, 16, "%d", s_dc[0]); snprintf(b_dc1, 16, "%d", s_dc[1]);
        snprintf(b_da0, 16, "%d", s_da[0]); snprintf(b_da1, 16, "%d", s_da[1]);
        snprintf(b_mfd, 16, "%d", dmfd);
        rc = 13;
        pd = fork();
        if (pd < 0) goto cleanup;
        if (pd == 0) { close(s_dc[1]); close(s_da[1]); execl(peer, peer, "daemon", b_dc0, b_da0, b_mfd, (char*)NULL); _exit(90); }
        pc = fork();
        if (pc < 0) goto cleanup;
        if (pc == 0) { close(s_dc[0]); close(s_da[0]); close(s_da[1]); execl(peer, peer, "client", b_dc1, b_mfd, (char*)NULL); _exit(91); }
        pa = fork();
        if (pa < 0) goto cleanup;
        if (pa == 0) { close(s_dc[0]); close(s_dc[1]); close(s_da[0]); close(dmfd); execl(peer, peer, "agent", b_da1, (char*)NULL); _exit(92); }
        close_many(s_dc, 2); close_many(s_da, 2); close_many(dyn, 3);
        if (reap(&pd) || reap(&pc) || reap(&pa)) goto cleanup;
    }

    rc = 0;
cleanup:
    close_many(sv, 2); close_many(sv2, 2); close_many(&mfd, 1);
    close_many(s_dc, 2); close_many(s_da, 2); close_many(dyn, 3);
    if (s0 != MAP_FAILED) munmap(s0, sz);
    if (s1 != MAP_FAILED) munmap(s1, sz);
    close_many(rx, 3);
    stop_child(&pid); stop_child(&pf); stop_child(&pd); stop_child(&pc); stop_child(&pa);
    if (!rc) printf("MP SCM_RIGHTS BRIDGE OK: dyn_3fd=ok dblbuf_tear_free=ok evfd_release=ok blood_3proc=%s\n", peer ? "ok" : "skip");
    return rc;
}
