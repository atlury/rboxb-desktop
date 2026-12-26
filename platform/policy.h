// Renderers can accept a replacement sealed surface, never open a path.
// The loader and ALSA have separate requirements from the document services.
#include <sys/mman.h>
#include <sys/ioctl.h>
#if defined(__aarch64__)
#define RBD_ARCH AUDIT_ARCH_AARCH64
#elif defined(__x86_64__) && !defined(__ILP32__)
#define RBD_ARCH AUDIT_ARCH_X86_64
#else
#error unsupported desktop ABI
#endif

static int restrict_panel(int broker) {
    unsigned id=win.win_id;
    int term=broker && id==APP_TERM, media=broker==2 && id==APP_MEDIA, runtime=term || media;
    int writing=broker && (id==APP_EDIT || id==APP_PREFS || id==APP_KEYMAP || id==APP_NOTES || id==APP_PEOPLE);
    int reading=broker && id!=APP_CLOCK && id!=APP_CALENDAR && id!=APP_ACTIVITY;
    struct rlimit files={32,32}, memory={96*1024*1024,96*1024*1024};
    if (setrlimit(RLIMIT_NOFILE,&files) || setrlimit(RLIMIT_AS,&memory) ||
        prctl(PR_SET_DUMPABLE,0) || prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)) return -1;
#define RET(ok) BPF_STMT(BPF_RET|BPF_K,(ok)?SECCOMP_RET_ALLOW:SECCOMP_RET_ERRNO|EPERM)
#define MATCH(v,ok) BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,(v),0,1),RET(ok)
#define RULE(n,ok) MATCH(SYS_##n,ok)
#define STD(n) RULE(n,1)
#define ARG(i) BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,args[i]))
#define MASK(m) BPF_STMT(BPF_ALU|BPF_AND|BPF_K,(unsigned)(m))
#define CASE(n,...) BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_##n,0, \
    sizeof((struct sock_filter[]){__VA_ARGS__,RET(0)})/sizeof(struct sock_filter)),__VA_ARGS__,RET(0)
    struct sock_filter ins[]={
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,arch)),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,RBD_ARCH,1,0),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,nr)),
        STD(read),STD(write),
        // Pin the diagnostic executables or the single audio executable.
        CASE(close,ARG(0),MATCH(5,!runtime),BPF_JUMP(BPF_JMP|BPF_JGE|BPF_K,5,1,0),RET(1),
             BPF_JUMP(BPF_JMP|BPF_JGT|BPF_K,9,0,1),RET(1),RET(!term)),
        STD(sendto),STD(recvfrom),STD(recvmsg),STD(ppoll),
        // A replacement surface is accepted only on the panel's packet socket.
        CASE(getsockopt,ARG(0),BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,3,1,0),RET(media),
             ARG(1),BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SOL_SOCKET,1,0),RET(media),
             ARG(2),MATCH(SO_TYPE,1),RET(media)),
        STD(exit_group),STD(exit),STD(munmap),STD(mremap),STD(madvise),STD(brk),
        STD(clock_gettime),STD(futex),STD(rt_sigreturn),STD(getpid),STD(gettid),STD(getrandom),
        STD(fstat),
        RULE(newfstatat,reading),
        CASE(mmap,ARG(2),MASK(PROT_WRITE|PROT_EXEC),MATCH(PROT_EXEC,runtime),
             MATCH(PROT_WRITE|PROT_EXEC,0),RET(1)),
        CASE(mprotect,ARG(2),MASK(PROT_WRITE|PROT_EXEC),MATCH(PROT_WRITE|PROT_EXEC,0),RET(runtime)),
        RULE(statfs,broker && (id==APP_DRIVE || id==APP_DISK)),
        RULE(sysinfo,broker && (id==APP_ACTIVITY || id==APP_DOCTOR || runtime)),RULE(pread64,broker && (id==APP_ACTIVITY || id==APP_MEDIA || term)),
        RULE(getdents64,broker && (id==APP_TRACKER || id==APP_TASKS || id==APP_POWER || runtime)),
        RULE(geteuid,reading),RULE(lseek,reading),RULE(flock,writing),RULE(fsync,writing),
        CASE(fcntl,ARG(1),MATCH(F_GET_SEALS,1),MATCH(F_GETFL,reading),MATCH(F_GETFD,reading),
             BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,F_SETFD,1,0),RET(0),ARG(2),MATCH(FD_CLOEXEC,reading)),
        RULE(renameat,writing),CASE(renameat2,ARG(4),MATCH(RENAME_NOREPLACE,writing),MATCH(0,writing)),
        CASE(unlinkat,ARG(2),MATCH(0,writing)),
        // Audio may only execute its pinned slot 5. PTY tools occupy 5..9.
        CASE(execveat,ARG(4),BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,AT_EMPTY_PATH,1,0),RET(0),
             ARG(0),MATCH(5,runtime),BPF_JUMP(BPF_JMP|BPF_JGE|BPF_K,5,1,0),RET(0),
             BPF_JUMP(BPF_JMP|BPF_JGT|BPF_K,9,0,1),RET(0),RET(term)),
        RULE(setsid,term),CASE(dup3,ARG(1),MATCH(0,term),MATCH(1,term),MATCH(2,term)),RULE(wait4,term),RULE(getppid,term),
        RULE(setitimer,term),RULE(pidfd_open,term),RULE(pidfd_send_signal,term),
        CASE(prctl,ARG(0),MATCH(PR_SET_PDEATHSIG,term),MATCH(PR_SET_NAME,runtime),
             MATCH(PR_SET_NO_NEW_PRIVS,media),BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,PR_SET_DUMPABLE,1,0),RET(0),ARG(1),MATCH(0,media)),
        CASE(ioctl,ARG(1),MATCH(TIOCGPTN,term),MATCH(TIOCSPTLCK,term),MATCH(TIOCGPTPEER,term),
             MATCH(TIOCSCTTY,term),MATCH(TCGETS,runtime),MATCH(TIOCGWINSZ,runtime),MASK(0xff00),
             MATCH('A'<<8,media),MATCH('U'<<8,media)),
        RULE(clone,term),RULE(rt_sigaction,runtime),
        RULE(rt_sigprocmask,runtime),RULE(set_robust_list,runtime),RULE(set_tid_address,runtime),
        RULE(rseq,runtime),RULE(prlimit64,runtime),RULE(readlinkat,runtime),RULE(faccessat,runtime),
        RULE(getuid,runtime),RULE(getgid,runtime),RULE(getegid,runtime),RULE(getgroups,term),
        RULE(uname,term),RULE(clock_nanosleep,runtime),RULE(sched_getaffinity,runtime),
        RULE(sched_yield,runtime),RULE(sigaltstack,runtime),RULE(gettimeofday,runtime),
        RULE(fstatfs,runtime),RULE(writev,runtime),RULE(readv,runtime),RULE(pselect6,runtime),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_clone3,0,1),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|ENOSYS),
#ifdef __x86_64__
        STD(poll),CASE(dup2,ARG(1),MATCH(0,term),MATCH(1,term),MATCH(2,term)),RULE(alarm,term),RULE(arch_prctl,term),
        RULE(access,runtime),RULE(readlink,runtime),RULE(stat,runtime),RULE(lstat,runtime),
#endif
        CASE(openat,ARG(2),MASK(~(O_CLOEXEC|O_NONBLOCK|O_DIRECTORY|O_LARGEFILE|O_NOCTTY)),
             MATCH(O_RDONLY|O_NOFOLLOW,reading),MATCH(O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,writing),
             MATCH(O_RDONLY,runtime),MATCH(O_WRONLY,media),MATCH(O_RDWR,runtime),MATCH(O_RDWR|O_NOFOLLOW,runtime)),
        RET(0)
    };
#undef CASE
#undef MASK
#undef ARG
#undef STD
#undef RULE
#undef MATCH
#undef RET
    struct sock_fprog program={.len=sizeof ins/sizeof *ins,.filter=ins};
    return prctl(PR_SET_SECCOMP,SECCOMP_MODE_FILTER,&program);
}
