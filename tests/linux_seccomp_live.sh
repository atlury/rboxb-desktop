#!/bin/bash
# Exercise the existing C fixture with Blood's eight approved system calls.
set -euo pipefail
src=$(dirname "$0")/../src/linux_abi.blood
list=$(sed -n '/^const SECCOMP_ALLOW_LIST: \[u32; 8\] = \[/,/^\]/{ /^const/d; /^\]/d; p; }' "$src" | tr ',\n' '  ')
read -ra names <<<"$list"
[[ ${#names[@]} == 8 ]]
tmp=$(mktemp -d)
trap 'trap "" HUP INT TERM; rm -rf -- "$tmp"' EXIT
trap 'exit 1' HUP INT TERM
{
cat <<'SEC'
#define _GNU_SOURCE
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

static void install_filter(void) {
    struct sock_filter filter[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
#if defined(__x86_64__) && !defined(__ILP32__)
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0),
#elif defined(__aarch64__)
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_AARCH64, 1, 0),
#else
#error Unsupported ABI
#endif
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
#if defined(__x86_64__)
        BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 0x40000000U, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
#endif
SEC
for ((i=0; i<8; ++i)); do
    [[ ${names[i]} =~ ^SYS_[A-Z0-9_]+$ ]]
    printf '        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_%s, %d, 0),\n' \
        "$(tr A-Z a-z <<<"${names[i]#SYS_}")" "$((8-i))"
done
cat <<'SEC'
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    struct sock_fprog prog = {
        .len = (unsigned short)(sizeof(filter) / sizeof(filter[0])),
        .filter = filter,
    };
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) _exit(90);
    if (syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &prog) != 0) _exit(91);
}

int main(void) {
    int p[2];
    if (pipe(p) != 0) return 1;
    pid_t c1 = fork();
    if (c1 < 0) return 1;
    if (c1 == 0) {
        close(p[0]);
        install_filter();
        ssize_t n = write(p[1], "OK", 2);
        close(p[1]);
        syscall(SYS_exit_group, n == 2 ? 0 : 2);
    }
    close(p[1]);
    char buf[4] = {0};
    ssize_t nr = read(p[0], buf, 2);
    close(p[0]);
    int st1 = 0;
    if (waitpid(c1, &st1, 0) != c1) return 1;
    if (!WIFEXITED(st1) || WEXITSTATUS(st1) != 0 || nr != 2 || buf[0] != 'O' || buf[1] != 'K') {
        fprintf(stderr, "allowed child failed st=%d nr=%zd\n", st1, nr);
        return 2;
    }

    pid_t c2 = fork();
    if (c2 < 0) return 1;
    if (c2 == 0) {
        install_filter();
        /* Forbidden syscall: kernel must kill this process with SIGSYS (31). */
        (void)syscall(SYS_getpid);
        syscall(SYS_exit_group, 0);
    }
    int st2 = 0;
    if (waitpid(c2, &st2, 0) != c2) return 1;
    if (!WIFSIGNALED(st2) || WTERMSIG(st2) != 31) {
        fprintf(stderr, "forbidden child NOT killed with SIGSYS: st=%d\n", st2);
        return 3;
    }
    printf("Linux kernel seccomp BPF verified: allow=OK(exit 0), forbidden getpid=SIGSYS(31)\n");
    return 0;
}
SEC
} >"$tmp/probe.c"
cc -std=c11 -O2 -Wall -Werror "$tmp/probe.c" -o "$tmp/probe"
timeout 10 "$tmp/probe"
