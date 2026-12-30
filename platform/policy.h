// Renderers can accept a replacement sealed surface, never open a path.
// The loader and ALSA have separate requirements from the document services.
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <linux/landlock.h>
#if defined(__aarch64__)
#define RBD_ARCH AUDIT_ARCH_AARCH64
#elif defined(__x86_64__) && !defined(__ILP32__)
#include <asm/prctl.h>
#define RBD_ARCH AUDIT_ARCH_X86_64
#else
#error unsupported desktop ABI
#endif

// The loader itself needs execute permission. Constrain its input files as
// well, including dlopen dependencies. No grants on the working directory,
// /proc as a whole, or user-controlled configuration.
static int pin_rule(int rules,int fd,uint64_t access) {
    struct landlock_path_beneath_attr rule={.parent_fd=fd,.allowed_access=access};
    return syscall(SYS_landlock_add_rule,rules,LANDLOCK_RULE_PATH_BENEATH,&rule,0);
}

static int pin_path(int rules,const char *path,mode_t kind,uint64_t access,int optional) {
    int fd=open(path,O_PATH|O_CLOEXEC);
    if (fd<0) return optional && errno==ENOENT?0:-1;
    struct stat st;
    int rc=-1;
    if (!fstat(fd,&st) && !st.st_uid && (st.st_mode&S_IFMT)==kind &&
        (kind==S_IFCHR || !(st.st_mode&022))) rc=pin_rule(rules,fd,access);
    close(fd);
    return rc;
}

// Only existing playback and control nodes. Do not grant write access to
// every file below a path, or to other classes of sound device.
static int pin_sound(int rules,uint64_t rw) {
    DIR *sound=opendir("/dev/snd");
    if (!sound) return errno==ENOENT?0:-1;
    int rc=pin_rule(rules,dirfd(sound),LANDLOCK_ACCESS_FS_READ_DIR);
    while (!rc) {
        errno=0;
        struct dirent *e=readdir(sound);
        if (!e) { if (errno) rc=-1;break; }
        const char *n=e->d_name;
        if (strncmp(n,"controlC",8) && (strncmp(n,"pcmC",4) || n[strlen(n)-1]!='p')) continue;
        char path[64];
        int len=snprintf(path,sizeof path,"/dev/snd/%s",n);
        if (len<0 || (size_t)len>=sizeof path) { rc=-1; break; }
        rc=pin_path(rules,path,S_IFCHR,rw,0);
    }
    closedir(sound);
    return rc;
}

static int pin_execution(int first,int count) {
#if defined(__aarch64__)
#define RBD_LIB "/lib/aarch64-linux-gnu/"
    const char *loader="/lib/ld-linux-aarch64.so.1";
#else
#define RBD_LIB "/lib/x86_64-linux-gnu/"
    const char *loader="/lib64/ld-linux-x86-64.so.2";
#endif
    const uint64_t read=LANDLOCK_ACCESS_FS_READ_FILE,rw=read|LANDLOCK_ACCESS_FS_WRITE_FILE;
    const uint64_t exec=LANDLOCK_ACCESS_FS_EXECUTE,dir=LANDLOCK_ACCESS_FS_READ_DIR;
    if (prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)) return -1;
    struct landlock_ruleset_attr set={.handled_access_fs=exec|rw|dir};
    int rules=syscall(SYS_landlock_create_ruleset,&set,sizeof set,0),rc=-1;
    if (rules<0) return -1;
    for (int i=0;i<count;i++) if (pin_rule(rules,first+i,exec|read)) goto out;
    if (pin_path(rules,loader,S_IFREG,exec|read,0) ||
        pin_path(rules,RBD_LIB "libc.so.6",S_IFREG,read,0) ||
        pin_path(rules,RBD_LIB "libm.so.6",S_IFREG,read,1) ||
        pin_path(rules,RBD_LIB "libgcc_s.so.1",S_IFREG,read,1) ||
        pin_path(rules,"/etc/ld.so.cache",S_IFREG,read,1) ||
        pin_path(rules,"/dev/null",S_IFCHR,rw,0)) goto out;
    if (count==1) {
        static const char *const config[]={"/etc/asound.conf","/usr/share/alsa/alsa.conf",
            "/usr/share/alsa/cards/aliases.conf","/usr/share/alsa/cards/vc4-hdmi.conf",
            "/usr/share/alsa/pcm/hdmi.conf","/usr/share/alsa/pcm/default.conf"};
        for (size_t i=0;i<sizeof config/sizeof *config;i++)
            if (pin_path(rules,config[i],S_IFREG,read,1)) goto out;
        if (pin_path(rules,RBD_LIB "libasound.so.2",S_IFREG,read,0) || pin_sound(rules,rw)) goto out;
    } else {
        static const char *const inputs[]={"/etc/passwd","/etc/group","/etc/nsswitch.conf",
            "/etc/localtime","/proc/uptime","/proc/loadavg"};
        for (size_t i=0;i<sizeof inputs/sizeof *inputs;i++)
            if (pin_path(rules,inputs[i],S_IFREG,read,1)) goto out;
        // forkpty opens both ptmx and the dynamically assigned slave.
        if (pin_path(rules,"/dev/pts",S_IFDIR,rw,0)) goto out;
    }
    rc=syscall(SYS_landlock_restrict_self,rules,0);
out:
    close(rules);
    return rc;
#undef RBD_LIB
}

static int restrict_panel(int broker) {
    unsigned id=win.win_id;
    int term=broker==3 && id==APP_TERM, media=broker==2 && id==APP_MEDIA, runtime=term || media;
    int writing=broker && (id==APP_EDIT || id==APP_PREFS || id==APP_KEYMAP || id==APP_NOTES || id==APP_PEOPLE);
    int reading=broker && (term || id!=APP_TERM) && id!=APP_CLOCK && id!=APP_CALENDAR && id!=APP_ACTIVITY;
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
        // Terminal keeps 5..9 across launches. Media sets FD_CLOEXEC on
        // 5. Its loader and ALSA must be able to reuse and close that slot.
        CASE(close,ARG(0),MATCH(5,!term),BPF_JUMP(BPF_JMP|BPF_JGE|BPF_K,5,1,0),RET(1),
             BPF_JUMP(BPF_JMP|BPF_JGT|BPF_K,9,0,1),RET(1),RET(!term)),
        STD(sendto),STD(recvfrom),STD(recvmsg),STD(ppoll),
        // A replacement surface is accepted only on the panel's packet socket.
        CASE(getpeername,ARG(0),MATCH(3,media)),CASE(getsockname,ARG(0),MATCH(3,media)),
        CASE(getsockopt,
             ARG(1),BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SOL_SOCKET,1,0),RET(media),
             ARG(2),MATCH(SO_TYPE,1),RET(media)),
        STD(exit_group),STD(exit),STD(munmap),STD(mremap),STD(madvise),STD(brk),
        STD(clock_gettime),STD(futex),STD(rt_sigreturn),STD(getpid),STD(gettid),STD(getrandom),
        STD(fstat),
        RULE(newfstatat,reading),
        CASE(mmap,ARG(2),MASK(PROT_WRITE|PROT_EXEC),MATCH(PROT_WRITE|PROT_EXEC,0),
             BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,PROT_EXEC,1,0),RET(1),
             ARG(3),MASK(MAP_TYPE|MAP_ANONYMOUS),MATCH(MAP_PRIVATE,runtime)),
        CASE(mprotect,ARG(2),MASK(PROT_EXEC),MATCH(PROT_EXEC,0),RET(runtime)),
        RULE(statfs,broker && (id==APP_DRIVE || id==APP_DISK)),
        RULE(sysinfo,broker && (id==APP_ACTIVITY || id==APP_DOCTOR || runtime)),RULE(pread64,broker && (id==APP_ACTIVITY || id==APP_MEDIA || term)),
        RULE(getdents64,broker && (id==APP_TRACKER || id==APP_TASKS || id==APP_POWER || runtime)),
        RULE(geteuid,reading),RULE(lseek,reading),RULE(flock,writing),RULE(fsync,writing),
        CASE(fcntl,ARG(1),MATCH(F_GET_SEALS,1),MATCH(F_GETFL,reading),MATCH(F_GETFD,reading),
             BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,F_SETFD,1,0),RET(0),ARG(2),MATCH(FD_CLOEXEC,reading)),
        RULE(renameat,writing),CASE(renameat2,ARG(4),MATCH(RENAME_NOREPLACE,writing),MATCH(0,writing)),
        CASE(unlinkat,ARG(2),MATCH(0,writing)),
        // Seccomp checks flags and descriptor numbers. Only Landlock
        // restricts the executable path. The filter cannot read a string.
        CASE(execveat,ARG(4),BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,AT_EMPTY_PATH,1,0),RET(0),
             ARG(0),MATCH(5,runtime),BPF_JUMP(BPF_JMP|BPF_JGE|BPF_K,5,1,0),RET(0),
             BPF_JUMP(BPF_JMP|BPF_JGT|BPF_K,9,0,1),RET(0),RET(term)),
        RULE(setsid,term),CASE(dup3,ARG(1),MATCH(0,term),MATCH(1,term),MATCH(2,term)),RULE(wait4,term),RULE(getppid,term),
        RULE(setitimer,term),RULE(pidfd_open,term),RULE(pidfd_send_signal,term),
        CASE(prctl,ARG(0),MATCH(PR_SET_PDEATHSIG,term),MATCH(PR_SET_NAME,runtime),
             MATCH(PR_SET_NO_NEW_PRIVS,media),MATCH(PR_SET_SECCOMP,media),BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,PR_SET_DUMPABLE,1,0),RET(0),ARG(1),MATCH(0,media)),
        CASE(ioctl,ARG(1),MATCH(TIOCGPTN,term),MATCH(TIOCSPTLCK,term),MATCH(TIOCGPTPEER,term),
             MATCH(TIOCSCTTY,term),MATCH(TCGETS,runtime),MATCH(TIOCGWINSZ,runtime),MASK(0xff00),
             MATCH('A'<<8,media),MATCH('U'<<8,media)),
        RULE(clone,term),RULE(rt_sigaction,runtime),
        RULE(rt_sigprocmask,runtime),RULE(set_robust_list,runtime),RULE(set_tid_address,runtime),
        RULE(rt_sigpending,runtime),RULE(rt_sigtimedwait,runtime),
        RULE(rseq,runtime),RULE(prlimit64,runtime),RULE(readlinkat,runtime),RULE(faccessat,runtime),
        CASE(close_range,ARG(0),MATCH(4,media)),
        RULE(getuid,runtime),RULE(getgid,runtime),RULE(getegid,runtime),RULE(getgroups,term),
        RULE(uname,term),RULE(clock_nanosleep,runtime),RULE(sched_getaffinity,runtime),
        RULE(sched_yield,runtime),RULE(sigaltstack,runtime),RULE(gettimeofday,runtime),
        RULE(fstatfs,runtime),RULE(writev,runtime),RULE(readv,runtime),RULE(pselect6,runtime),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_clone3,0,1),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|ENOSYS),
#ifdef __x86_64__
        STD(poll),CASE(dup2,ARG(1),MATCH(0,term),MATCH(1,term),MATCH(2,term)),RULE(alarm,term),
        // The trusted ELF loader installs the TLS base after exec.
        CASE(arch_prctl,ARG(0),MATCH(ARCH_SET_FS,runtime)),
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
    _Static_assert(sizeof ins/sizeof *ins<=BPF_MAXINSNS,"seccomp instruction limit");
    struct sock_fprog program={.len=sizeof ins/sizeof *ins,.filter=ins};
    return prctl(PR_SET_SECCOMP,SECCOMP_MODE_FILTER,&program);
}
