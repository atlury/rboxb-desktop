"""Real Linux kernel seccomp(SECCOMP_SET_MODE_FILTER) BPF enforcement proof.
Compiles a tiny C harness using the EXACT syscall allowlist from src/linux_abi.blood
and proves: (1) allowed syscalls pass and write 'OK'; (2) forbidden getpid is killed
by the Linux kernel with SIGSYS (31).
"""
from pathlib import Path
import re, subprocess, sys, tempfile

src = (Path(__file__).resolve().parents[1] / "src" / "linux_abi.blood").read_text()
m = re.search(r"const SECCOMP_ALLOW_LIST: \[u32; 8\] = \[(.*?)\]", src, re.S)
assert m, "missing SECCOMP_ALLOW_LIST"
names = [s.strip() for s in m.group(1).split(",") if s.strip()]
assert len(names) == 8, names
c_names = ["SYS_" + n[4:].lower() for n in names]

c_code = f"""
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

static void install_filter(void) {{
    struct sock_filter filter[] = {{
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        {", ".join(f"BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, {cn}, {8-i}, 0)" for i, cn in enumerate(c_names))},
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    }};
    struct sock_fprog prog = {{
        .len = (unsigned short)(sizeof(filter) / sizeof(filter[0])),
        .filter = filter,
    }};
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) _exit(90);
    if (syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &prog) != 0) _exit(91);
}}

int main(void) {{
    int p[2];
    if (pipe(p) != 0) return 1;
    pid_t c1 = fork();
    if (c1 == 0) {{
        close(p[0]);
        install_filter();
        ssize_t n = write(p[1], "OK", 2);
        close(p[1]);
        syscall(SYS_exit_group, n == 2 ? 0 : 2);
    }}
    close(p[1]);
    char buf[4] = {{0}};
    ssize_t nr = read(p[0], buf, 2);
    close(p[0]);
    int st1 = 0;
    waitpid(c1, &st1, 0);
    if (!WIFEXITED(st1) || WEXITSTATUS(st1) != 0 || nr != 2 || buf[0] != 'O' || buf[1] != 'K') {{
        fprintf(stderr, "allowed child failed st=%d nr=%zd\\n", st1, nr);
        return 2;
    }}

    pid_t c2 = fork();
    if (c2 == 0) {{
        install_filter();
        /* Forbidden syscall: kernel must kill this process with SIGSYS (31). */
        (void)syscall(SYS_getpid);
        syscall(SYS_exit_group, 0);
    }}
    int st2 = 0;
    waitpid(c2, &st2, 0);
    if (!WIFSIGNALED(st2) || WTERMSIG(st2) != 31) {{
        fprintf(stderr, "forbidden child NOT killed with SIGSYS: st=%d\\n", st2);
        return 3;
    }}
    printf("Linux kernel seccomp BPF verified: allow=OK(exit 0), forbidden getpid=SIGSYS(31)\\n");
    return 0;
}}
"""

with tempfile.TemporaryDirectory() as d:
    exe = Path(d) / "seccomp_probe"
    subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-Werror", "-x", "c", "-", "-o", str(exe)],
                   input=c_code, text=True, check=True)
    out = subprocess.check_output([str(exe)], text=True, timeout=10)
    print(out, end="")
