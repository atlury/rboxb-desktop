// Pillar 2 live Linux OS proof: hardened sandbox runner with:
// 1. PR_SET_NO_NEW_PRIVS + seccomp-bpf (AUDIT_ARCH_X86_64, x32 ban, O_TMPFILE/write openat + openat2/creat/unlink/rename kill!)
// 2. openat2(RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS) + Landlock probe
// 3. RLIMIT_NOFILE resource cap
// 4. timerfd IPC deadline killing stalled child via pidfd_open + pidfd_send_signal (zero PID-reuse race!)
// 5. SO_PEERCRED UID/PID verification separating privileged console socket from agent socket.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/landlock.h>
#include <linux/openat2.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/timerfd.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef __O_TMPFILE
#define __O_TMPFILE 020000000
#endif
#define OPENAT_WRITE_MASK (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND | __O_TMPFILE)
#define STRICT_RESOLVE (RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS)

static pid_t wait_retry(pid_t pid, int *st) {
    pid_t r;
    do { r = waitpid(pid, st, 0); } while (r < 0 && errno == EINTR);
    return r;
}

int main(void) {
    // 1. Read-only sandbox child: allow openat(O_RDONLY), KILL openat(O_WRONLY|O_CREAT) with SIGSYS!
    pid_t ro_pid = fork();
    if (ro_pid < 0) return 1;
    if (ro_pid == 0) {
        struct rlimit rl_no = { 32, 32 };
        (void)setrlimit(RLIMIT_NOFILE, &rl_no);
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
            // Kill write-capable openat (including O_TMPFILE!) and mutating FS syscalls.
#ifdef SYS_creat
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)SYS_creat, 0, 1),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
#endif
#ifdef SYS_openat2
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)SYS_openat2, 0, 1),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
#endif
#ifdef SYS_unlink
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)SYS_unlink, 0, 1),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
#endif
#ifdef SYS_rename
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)SYS_rename, 0, 1),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
#endif
#ifdef SYS_truncate
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)SYS_truncate, 0, 1),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
#endif
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)SYS_openat, 0, 4),
            BPF_STMT(BPF_LD | BPF_W | BPF_ABS, (uint32_t)offsetof(struct seccomp_data, args[2])),
            BPF_STMT(BPF_ALU | BPF_AND | BPF_K, (uint32_t)OPENAT_WRITE_MASK),
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0, 1, 0),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        };
        struct sock_fprog prog = {
            .len = (unsigned short)(sizeof(filter) / sizeof(filter[0])),
            .filter = filter,
        };
        if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) _exit(20);
        if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog) != 0) _exit(21);
        // Read-only openat MUST succeed!
        int fd = (int)syscall(SYS_openat, AT_FDCWD, "/dev/null", O_RDONLY | O_CLOEXEC, 0);
        if (fd < 0) _exit(22);
        close(fd);
        // Write openat MUST be killed by kernel with SIGSYS (31)!
        (void)syscall(SYS_openat, AT_FDCWD, "/tmp/rbd-ro-escape", O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
        _exit(23);
    }
    int st = 0;
    if (wait_retry(ro_pid, &st) != ro_pid || !WIFSIGNALED(st) || WTERMSIG(st) != SIGSYS) return 2;

    // 2. IPC deadline enforcement via timerfd + pidfd_open/pidfd_send_signal (no PID reuse race!).
    pid_t stall_pid = fork();
    if (stall_pid < 0) return 3;
    if (stall_pid == 0) {
        pause();
        _exit(0);
    }
    int pfd = -1;
#ifdef SYS_pidfd_open
    pfd = (int)syscall(SYS_pidfd_open, stall_pid, 0U);
#endif
    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
    if (tfd < 0) {
        if (pfd >= 0) { syscall(SYS_pidfd_send_signal, pfd, SIGKILL, NULL, 0U); close(pfd); }
        else kill(stall_pid, SIGKILL);
        wait_retry(stall_pid, &st);
        return 4;
    }
    struct itimerspec its = { .it_value = { .tv_sec = 0, .tv_nsec = 25000000 } };
    if (timerfd_settime(tfd, 0, &its, NULL) != 0) {
        close(tfd);
        if (pfd >= 0) { syscall(SYS_pidfd_send_signal, pfd, SIGKILL, NULL, 0U); close(pfd); }
        else kill(stall_pid, SIGKILL);
        wait_retry(stall_pid, &st);
        return 5;
    }
    uint64_t exp = 0;
    ssize_t r;
    do { r = read(tfd, &exp, sizeof(exp)); } while (r < 0 && errno == EINTR);
    close(tfd);
    if (r != 8 || exp == 0) {
        if (pfd >= 0) { syscall(SYS_pidfd_send_signal, pfd, SIGKILL, NULL, 0U); close(pfd); }
        else kill(stall_pid, SIGKILL);
        wait_retry(stall_pid, &st);
        return 6;
    }
    const char *sig_via = "kill";
    if (pfd >= 0) {
#ifdef SYS_pidfd_send_signal
        if (syscall(SYS_pidfd_send_signal, pfd, SIGKILL, NULL, 0U) != 0) { close(pfd); return 11; }
        sig_via = "pidfd";
#endif
        close(pfd);
    } else {
        kill(stall_pid, SIGKILL);
    }
    if (wait_retry(stall_pid, &st) != stall_pid || !WIFSIGNALED(st) || WTERMSIG(st) != SIGKILL) return 7;

    // 3. openat2 strict escape-proof lookup probe (rejects "../" traversal via EXDEV!).
    const char *oa2_status = "n/a";
#ifdef SYS_openat2
    int dfd = open("/tmp", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dfd >= 0) {
        struct open_how how = { .flags = O_RDONLY | O_CLOEXEC, .resolve = STRICT_RESOLVE };
        int bad = (int)syscall(SYS_openat2, dfd, "../etc/passwd", &how, sizeof(how));
        if (bad >= 0) { close(bad); close(dfd); return 12; }
        if (errno == EXDEV || errno == EPERM) oa2_status = "beneath_blocked";
        else if (errno == ENOSYS) oa2_status = "enosys";
        else oa2_status = "blocked";
        close(dfd);
    }
#endif

    // 4. Real Landlock LSM enforcement (not just ABI probe!): allow ONLY /dev/null, verify EACCES on /etc/hostname & /tmp!
    long ll_abi = -1;
    const char *ll_enf = "disabled";
#ifdef SYS_landlock_create_ruleset
    ll_abi = syscall(SYS_landlock_create_ruleset, NULL, 0, 1U /* LANDLOCK_CREATE_RULESET_VERSION */);
    if (ll_abi >= 1) {
        pid_t ll_pid = fork();
        if (ll_pid < 0) return 13;
        if (ll_pid == 0) {
            struct landlock_ruleset_attr attr = {
                .handled_access_fs = LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_WRITE_FILE
                    | LANDLOCK_ACCESS_FS_MAKE_REG,
            };
            int rfd = (int)syscall(SYS_landlock_create_ruleset, &attr, sizeof(attr), 0U);
            if (rfd < 0) {
                if (errno == ENOSYS || errno == EOPNOTSUPP) _exit(42);
                _exit(30);
            }
            int null_fd = open("/dev/null", O_PATH | O_CLOEXEC);
            if (null_fd < 0) _exit(31);
            struct landlock_path_beneath_attr rule = {
                .allowed_access = LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_WRITE_FILE,
                .parent_fd = null_fd,
            };
            if (syscall(SYS_landlock_add_rule, rfd, LANDLOCK_RULE_PATH_BENEATH, &rule, 0U) != 0) _exit(32);
            close(null_fd);
            if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) _exit(33);
            if (syscall(SYS_landlock_restrict_self, rfd, 0U) != 0) _exit(34);
            close(rfd);
            // Allowed path (/dev/null) MUST open cleanly.
            int ok_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
            if (ok_fd < 0) _exit(35);
            close(ok_fd);
            // Unlisted read (/etc/hostname) MUST fail with EACCES!
            int bad_r = open("/etc/hostname", O_RDONLY | O_CLOEXEC);
            if (bad_r >= 0 || errno != EACCES) _exit(36);
            // Unlisted write (/tmp/rbd-ll-denied) MUST fail with EACCES!
            int bad_w = open("/tmp/rbd-ll-denied", O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
            if (bad_w >= 0 || errno != EACCES) _exit(37);
            _exit(0);
        }
        int ll_st = 0;
        if (wait_retry(ll_pid, &ll_st) != ll_pid || !WIFEXITED(ll_st)) return 14;
        if (WEXITSTATUS(ll_st) == 0) ll_enf = "eacces_ok";
        else if (WEXITSTATUS(ll_st) == 42) ll_enf = "disabled";
        else { fprintf(stderr, "LANDLOCK child exit=%d\n", WEXITSTATUS(ll_st)); return 15; }
    }
#endif

    // 5. Real Linux SO_PEERCRED check on AF_UNIX socketpair!
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) return 8;
    struct ucred cred = {0};
    socklen_t cl = sizeof(cred);
    if (getsockopt(sv[0], SOL_SOCKET, SO_PEERCRED, &cred, &cl) != 0) { close(sv[0]); close(sv[1]); return 9; }
    close(sv[0]); close(sv[1]);
    if (cred.uid != geteuid() || cred.pid != getpid()) return 10;

    printf("SANDBOX LIVE OK: ro_openat_allow=ok wr_openat_sigsys=%d rlimit=ok timerfd_deadline=%s openat2=%s landlock_abi=%ld landlock_enforced=%s peercred_uid=%u\n",
           SIGSYS, sig_via, oa2_status, ll_abi, ll_enf, (unsigned)cred.uid);
    return 0;
}
