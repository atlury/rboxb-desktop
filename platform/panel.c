// Linux operations for native Blood applications. No desktop or global command socket.
#define _GNU_SOURCE
#include "client-abi/rbd_scene.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/resource.h>

static RbdClientWin win;
enum { TRACKER=1, EDIT=2, TERM=3, CALC=4 };

// Fail closed after attaching the private socket and buffers. Filesystem paths
// are constrained by the adapter. This filter restricts syscall families, not names.
static int restrict_panel(void) {
    unsigned id=win.win_id;
    struct rlimit files={32,32}, memory={96*1024*1024,96*1024*1024};
    if (setrlimit(RLIMIT_NOFILE,&files) || setrlimit(RLIMIT_AS,&memory) ||
        prctl(PR_SET_DUMPABLE,0) || prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)) return -1;
#define RULE(n,allow) BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_##n,0,1), \
                      BPF_STMT(BPF_RET|BPF_K,(allow)?SECCOMP_RET_ALLOW:SECCOMP_RET_ERRNO|EPERM)
#define STD(n) RULE(n,1)
#define PTY(n) RULE(n,id==TERM)
    struct sock_filter ins[]={
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,arch)),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,AUDIT_ARCH_AARCH64,1,0),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,nr)),
        STD(read),STD(write),STD(close),STD(sendto),STD(recvfrom),STD(recvmsg),STD(ppoll),
        STD(exit_group),STD(exit),STD(mmap),STD(munmap),STD(mremap),STD(madvise),STD(brk),
        STD(clock_gettime),STD(futex),STD(rt_sigreturn),STD(getpid),STD(gettid),STD(getrandom),
        STD(fstat),STD(newfstatat),STD(fcntl),STD(lseek),STD(geteuid),
        RULE(getdents64,id==TRACKER),RULE(fsync,id==EDIT),RULE(renameat,id==EDIT),RULE(unlinkat,id==EDIT),
        PTY(execve),PTY(clone),PTY(wait4),PTY(ioctl),PTY(dup3),PTY(dup),PTY(setsid),
        PTY(prctl),PTY(getppid),PTY(setitimer),PTY(rt_sigaction),PTY(rt_sigprocmask),
        PTY(set_tid_address),PTY(set_robust_list),PTY(rseq),PTY(prlimit64),PTY(mprotect),
        PTY(getuid),PTY(getgid),PTY(getegid),PTY(getgroups),PTY(uname),PTY(sysinfo),
        PTY(pread64),PTY(readlinkat),PTY(faccessat),PTY(writev),PTY(readv),PTY(statx),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_openat,1,0),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|EPERM),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,args[2])),
        BPF_STMT(BPF_ALU|BPF_AND|BPF_K,O_ACCMODE|O_CREAT|O_TRUNC|O_APPEND|O_DIRECTORY|O_EXCL),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,O_DIRECTORY,0,1),
        BPF_STMT(BPF_RET|BPF_K,id==TRACKER || id==EDIT?SECCOMP_RET_ALLOW:SECCOMP_RET_ERRNO|EPERM),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,O_WRONLY|O_CREAT|O_EXCL,0,1),
        BPF_STMT(BPF_RET|BPF_K,id==EDIT?SECCOMP_RET_ALLOW:SECCOMP_RET_ERRNO|EPERM),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,O_RDONLY,0,1),
        BPF_STMT(BPF_RET|BPF_K,id==EDIT || id==TERM?SECCOMP_RET_ALLOW:SECCOMP_RET_ERRNO|EPERM),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,O_RDWR,0,1),
        BPF_STMT(BPF_RET|BPF_K,id==TERM?SECCOMP_RET_ALLOW:SECCOMP_RET_ERRNO|EPERM),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|EPERM)
    };
    struct sock_fprog program={.len=sizeof ins/sizeof *ins,.filter=ins};
    return prctl(PR_SET_SECCOMP,SECCOMP_MODE_FILTER,&program);
}

int rbd_connect(void) {
    uint32_t size;
    if (recv(3,&size,sizeof size,MSG_TRUNC)!=sizeof size || fcntl(3,F_SETFD,FD_CLOEXEC) ||
        rbd_accept(&win,3,size&65535,size>>16) || win.win_id>CALC) return -1;
    const char *names[]={"","Tracker","StyledEdit","Terminal","DeskCalc"};
    prctl(PR_SET_NAME,names[win.win_id]);
    if (restrict_panel()) return -1;
    return win.win_id;
}

int rbd_size(void) { return win.width+win.height*65536; }

static RbdNode nodes[PANEL_NODES];
static char commands[PANEL_NODES][96];
static unsigned count;

int rbd_button_action(const char *name,size_t n,const char *cmd,size_t len,int x,int y,int r,int b) {
    if (!n && !len) { count=0; return 0; }
    if (count>=PANEL_NODES-1 || !n || n>=32 || !len || len>=96 || x<0 || y<0 ||
        x>=r || y>=b || r>(int)win.width || b>(int)win.height) return -1;
    RbdNode *a=&nodes[++count];
    *a=(RbdNode){.role=RBD_ROLE_BUTTON,.flags=RBD_FLAG_VISIBLE|RBD_FLAG_ENABLED,
                 .subtree_len=1,.x1=x,.y1=y,.x2=r,.y2=b};
    memcpy(a->name,name,n);
    memcpy(commands[count],cmd,len);
    commands[count][len]=0;
    return 0;
}

int rbd_post(const uint8_t *data,size_t len,int dirty) {
    if (!data || !win.size || len!=win.size) return -1;
    const char *names[]={"","Location","Note","Command","Expression"};
    RbdNode node={.role=RBD_ROLE_LABEL,.flags=RBD_FLAG_VISIBLE,.subtree_len=1,
                  .x2=win.width,.y2=win.height};
    strcpy(node.name,names[win.win_id]);
    if (dirty) strcat(node.name,dirty<0?" (attention)":" (modified)");
    memcpy(rbd_win_back_pixels(&win),data,len);
    nodes[0]=node;
    if (rbd_win_publish_tree(&win,nodes,count+1) || rbd_win_commit(&win)) return -1;
    return rbd_win_wait_release(&win,5000);
}

int rbd_wait(uint8_t *data,size_t cap) {
    struct { RbdWireHdr h; uint8_t data[96]; } msg;
    ssize_t n=recv(3,&msg,sizeof msg,MSG_TRUNC);
    if (n==sizeof msg.h && msg.h.magic==RBD_PROTO_MAGIC && msg.h.op==RBD_OP_RESIZE &&
        msg.h.win_id==win.win_id && msg.h.epoch && msg.h.epoch<=win.epoch) {
        RbdClientWin next;
        if (rbd_accept(&next,3,msg.h.len&65535,msg.h.len>>16) || next.win_id!=win.win_id) return -1;
        RbdWireHdr ack={RBD_PROTO_MAGIC,RBD_OP_ACK,win.win_id,win.epoch,next.size};
        if (send(3,&ack,sizeof ack,MSG_NOSIGNAL)!=sizeof ack) return -1;
        next.epoch=win.epoch;
        rbd_win_destroy(&win);
        win=next;
        return 97;
    }
    if (n==sizeof msg.h+32 && msg.h.magic==RBD_PROTO_MAGIC && msg.h.op==RBD_OP_CLICK &&
        msg.h.win_id==win.win_id && msg.h.len==32) {
        for (unsigned i=1;msg.h.epoch==win.epoch && i<=count;i++) {
            if (!memcmp(nodes[i].name,msg.data,32)) {
                size_t len=strlen(commands[i]);
                if (len>cap) return -1;
                memcpy(data,commands[i],len);
                return len;
            }
        }
        return 0; // a queued action refers to an older visible generation
    }
    if (n<=(ssize_t)sizeof msg.h || n>(ssize_t)sizeof msg ||
        msg.h.magic!=RBD_PROTO_MAGIC || msg.h.op!=RBD_OP_INPUT || msg.h.win_id!=win.win_id ||
        !msg.h.epoch || msg.h.epoch>win.epoch || msg.h.len>cap ||
        msg.h.len!=(size_t)n-sizeof msg.h) return -1;
    memcpy(data,msg.data,msg.h.len);
    return msg.h.len;
}

// Public places only, including their actual file types. Report truncation explicitly.
static int by_name(const void *a,const void *b) { return strcmp(a,b); }
int rbd_files(const char *cmd,size_t len,char *dst,size_t cap) {
    const char *places[]={"/","/usr","/usr/bin","/etc","/home","/lib"};
    const char *path=NULL;
    if (win.win_id!=TRACKER || cap!=4096) return -1;
    for (size_t i=0;i<sizeof places/sizeof *places;i++)
        if (len==strlen(places[i]) && !memcmp(cmd,places[i],len)) path=places[i];
    if (!path) return -1;
    int fd=open(path,O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (fd<0) return -1;
    DIR *d=fdopendir(fd);
    if (!d) { close(fd); return -1; }
    memset(dst,0,cap);
    int count=0,more=0;
    for (;;) {
        errno=0;
        struct dirent *e=readdir(d);
        if (!e) { if (errno) count=-1; break; }
        const char *s=e->d_name;
        if (*s=='.') continue;
        if (count==64) { more=1; break; }
        size_t n=strlen(s);
        if (n>61) { more=1; continue; }
        int ok=1;
        for (size_t i=0;i<n;i++) if (s[i]<32 || s[i]>126) ok=0;
        if (!ok) { more=1; continue; }
        char *p=dst+count++*64;
        memcpy(p,s,n);
        p[62]=n; p[63]=e->d_type==DT_DIR;
    }
    closedir(d);
    if (count<0) return -1;
    qsort(dst,count,64,by_name);
    return count+more*256;
}

// A session-private note. Retain the original until all local writes have succeeded.
// -2 means the new file is visible but its directory did not sync.
int rbd_note(int save,uint8_t *data,size_t cap,size_t len) {
    if (win.win_id!=EDIT || cap!=128 || len>cap) return -1;
    int d=open("notes",O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (d<0) return -1;
    struct stat st;
    int rc=-1;
    if (fstat(d,&st) || st.st_uid!=geteuid() || (st.st_mode&077)) goto done;
    if (!save) {
        int fd=openat(d,"Note.txt",O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
        if (fd<0) { if (errno==ENOENT) rc=0; goto done; }
        if (!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_uid==geteuid() && st.st_nlink==1 &&
            st.st_size>=0 && st.st_size<=(off_t)len && read(fd,data,len)==st.st_size) {
            rc=st.st_size;
            for (int i=0;i<st.st_size;i++) if (data[i]!=10 && (data[i]<32 || data[i]>126)) rc=-1;
        }
        close(fd);
    } else {
        char temp[40];
        snprintf(temp,sizeof temp,".note-%ld",(long)getpid());
        int fd=openat(d,temp,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
        if (fd<0) goto done;
        int ok=write(fd,data,len)==(ssize_t)len && !fsync(fd);
        if (close(fd) || !ok || renameat(d,temp,d,"Note.txt")) unlinkat(d,temp,0);
        else rc=fsync(d)?-2:0;
    }
done:
    close(d);
    return rc;
}

// One fixed diagnostic per PTY. No shell expansion, environment input, or general command execution.
int rbd_tool(const char *cmd,size_t len,char *dst,size_t cap) {
    const char *paths[]={"/bin/uname","/bin/date","/usr/bin/id","/usr/bin/uptime","/usr/bin/whoami"};
    if (win.win_id!=TERM || !cap || cap>4096) return -1;
    const char *path=NULL;
    for (size_t i=0;i<sizeof paths/sizeof *paths;i++) {
        const char *name=strrchr(paths[i],'/')+1;
        if (len==strlen(name) && !memcmp(cmd,name,len)) path=paths[i];
    }
    if (!path) return -1;
    int fd;
    pid_t parent=getpid(), pid=forkpty(&fd,NULL,NULL,NULL);
    if (pid<0) return -1;
    if (!pid) {
        alarm(2);
        if (prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=parent) _exit(126);
        execve(path,(char *const[]){(char *)path,!strcmp(path,"/bin/uname")?"-srm":NULL,NULL},(char *const[]){"LC_ALL=C",NULL});
        _exit(127);
    }
    size_t n=0;
    int status,ok=0;
    struct pollfd f={fd,POLLIN,0};
    while (n<cap && poll(&f,1,2500)>0) {
        ssize_t k=read(fd,dst+n,cap-n);
        if (k<=0) { ok=!k || errno==EIO; break; }
        n+=k;
    }
    close(fd);
    // The child has a real-time alarm. The window owner never waits for this PTY.
    if (waitpid(pid,&status,0)!=pid || !ok || !WIFEXITED(status) || WEXITSTATUS(status)) return -1;
    return n;
}
