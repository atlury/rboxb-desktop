// Real Linux kernel SCM_RIGHTS sealed-memfd FD passing + timerfd + signalfd + seccomp-bpf check.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/memfd.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/timerfd.h>
#include <sys/wait.h>
#include <unistd.h>

static ssize_t write_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t r = write(fd, p + done, len - done);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (r == 0) return -1;
        done += (size_t)r;
    }
    return (ssize_t)done;
}

static ssize_t read_all(int fd, void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t r = read(fd, p + done, len - done);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (r == 0) return (ssize_t)done;
        done += (size_t)r;
    }
    return (ssize_t)done;
}

static pid_t waitpid_retry(pid_t pid, int *status) {
    pid_t r;
    do { r = waitpid(pid, status, 0); } while (r < 0 && errno == EINTR);
    return r;
}

static int send_fd(int sock, int fd) {
    char dummy = 'R';
    struct iovec iov = { .iov_base = &dummy, .iov_len = 1 };
    union { char buf[CMSG_SPACE(sizeof(int))]; struct cmsghdr align; } u;
    memset(&u, 0, sizeof(u));
    struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = u.buf, .msg_controllen = sizeof(u.buf) };
    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
    cmsg->cmsg_level = SOL_SOCKET;
    cmsg->cmsg_type = SCM_RIGHTS;
    cmsg->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(cmsg), &fd, sizeof(int));
    ssize_t r;
    do { r = sendmsg(sock, &msg, MSG_NOSIGNAL); } while (r < 0 && errno == EINTR);
    return r == 1 ? 0 : -1;
}

static int recv_fd(int sock) {
    char dummy = 0;
    struct iovec iov = { .iov_base = &dummy, .iov_len = 1 };
    union { char buf[CMSG_SPACE(sizeof(int))]; struct cmsghdr align; } u;
    memset(&u, 0, sizeof(u));
    struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = u.buf, .msg_controllen = sizeof(u.buf) };
    ssize_t r;
    do { r = recvmsg(sock, &msg, MSG_CMSG_CLOEXEC); } while (r < 0 && errno == EINTR);
    if (r < 0) return -1;
    int got_fd = -1;
    int bad = (r != 1) || ((msg.msg_flags & MSG_CTRUNC) != 0);
    for (struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg); cmsg != NULL; cmsg = CMSG_NXTHDR(&msg, cmsg)) {
        if (cmsg->cmsg_level == SOL_SOCKET && cmsg->cmsg_type == SCM_RIGHTS) {
            if (cmsg->cmsg_len < CMSG_LEN(0)) { bad = 1; continue; }
            size_t nbytes = cmsg->cmsg_len - CMSG_LEN(0);
            size_t nfd = nbytes / sizeof(int);
            if ((nbytes % sizeof(int)) != 0 || nfd != 1) bad = 1;
            const unsigned char *data = CMSG_DATA(cmsg);
            for (size_t i = 0; i < nfd; i++) {
                int fd = -1;
                memcpy(&fd, data + i * sizeof(int), sizeof(int));
                if (got_fd < 0 && !bad) {
                    got_fd = fd;
                } else {
                    if (fd >= 0) close(fd);
                    bad = 1;
                }
            }
        } else {
            bad = 1;
        }
    }
    if (bad) {
        if (got_fd >= 0) close(got_fd);
        return -1;
    }
    return got_fd;
}

int main(void) {
    // 1. Sealed memfd passed across separate OS processes via AF_UNIX SCM_RIGHTS!
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) return 1;
    int mfd = memfd_create("rbd-scm", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (mfd < 0) return 2;
    const char *payload = "RBD-SCM-RIGHTS";
    if (write_all(mfd, payload, 14) != 14) return 3;
    int seals = F_SEAL_SEAL | F_SEAL_WRITE | F_SEAL_GROW | F_SEAL_SHRINK;
    if (fcntl(mfd, F_ADD_SEALS, seals) != 0) return 4;
    pid_t pid = fork();
    if (pid < 0) return 4;
    if (pid == 0) {
        close(sv[0]); close(mfd);
        int rx_fd = recv_fd(sv[1]);
        if (rx_fd < 0) _exit(10);
        if ((fcntl(rx_fd, F_GET_SEALS, 0) & seals) != seals) _exit(11);
        if (lseek(rx_fd, 0, SEEK_SET) != 0) _exit(12);
        char buf[15] = {0};
        if (read_all(rx_fd, buf, 14) != 14 || strcmp(buf, payload) != 0) _exit(12);
        // Write MUST fail with EPERM after seal!
        if (write(rx_fd, "x", 1) != -1 || errno != EPERM) _exit(13);
        close(rx_fd); close(sv[1]);
        _exit(0);
    }
    close(sv[1]);
    if (send_fd(sv[0], mfd) != 0) return 5;
    close(mfd); close(sv[0]);
    int st = 0;
    if (waitpid_retry(pid, &st) != pid) return 6;
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) return 6;

    // 2. Real Linux timerfd_create + timerfd_settime expiration!
    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
    if (tfd < 0) return 7;
    struct itimerspec its = { .it_value = { .tv_sec = 0, .tv_nsec = 5000000 } };
    if (timerfd_settime(tfd, 0, &its, NULL) != 0) return 8;
    uint64_t exp = 0;
    if (read_all(tfd, &exp, 8) != 8 || exp == 0) return 9;
    close(tfd);

    // 3. Real Linux signalfd receipt!
    sigset_t mask; sigemptyset(&mask); sigaddset(&mask, SIGUSR1);
    if (sigprocmask(SIG_BLOCK, &mask, NULL) != 0) return 10;
    int sfd = signalfd(-1, &mask, SFD_CLOEXEC);
    if (sfd < 0) return 11;
    kill(getpid(), SIGUSR1);
    struct signalfd_siginfo si;
    if (read_all(sfd, &si, sizeof(si)) != (ssize_t)sizeof(si) || si.ssi_signo != SIGUSR1) return 12;
    close(sfd);

    // 4. Real Linux kernel seccomp-bpf enforcement in a forked child:
    //    allow everything except SYS_getpid -> SECCOMP_RET_KILL_PROCESS (SIGSYS).
    pid_t spid = fork();
    if (spid < 0) return 13;
    if (spid == 0) {
        struct sock_filter filter[] = {
#if defined(__x86_64__)
            BPF_STMT(BPF_LD | BPF_W | BPF_ABS, (uint32_t)offsetof(struct seccomp_data, arch)),
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
#endif
            BPF_STMT(BPF_LD | BPF_W | BPF_ABS, (uint32_t)offsetof(struct seccomp_data, nr)),
#if defined(__x86_64__)
            BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 0x40000000U, 0, 1),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
#endif
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)SYS_getpid, 0, 1),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        };
        struct sock_fprog prog = {
            .len = (unsigned short)(sizeof(filter) / sizeof(filter[0])),
            .filter = filter,
        };
        if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) _exit(20);
        if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog) != 0) _exit(21);
        (void)syscall(SYS_getpid);
        _exit(22); // unreachable if kernel killed us with SIGSYS
    }
    int sst = 0;
    if (waitpid_retry(spid, &sst) != spid) return 14;
    if (!WIFSIGNALED(sst) || WTERMSIG(sst) != SIGSYS) return 15;

    printf("LINUX SCM+TIMER+SIGNAL+SECCOMP OK: scm_rights_memfd=ok timerfd=ok signalfd=ok seccomp_sigsys=%d\n", WTERMSIG(sst));
    return 0;
}
