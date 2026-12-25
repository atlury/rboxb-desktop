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
#include <sys/file.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/resource.h>

#include "documents.h"
#include "display_time.h"
#include "counters.h"
static struct counters counters;
#include <sys/sysinfo.h>
#include <sys/statvfs.h>
#include <mntent.h>
static RbdClientWin win;
#include <sys/eventfd.h>
int media_start(int,int);
int media_read(unsigned char *);
static int tick=-1;
static unsigned preference,paused;
enum { TRACKER=1, EDIT=2, TERM=3, CALC=4 };

static int attach_service(void);
// After attachment even the editor and terminal renderers have no pathname,
// process creation, device ioctl, signalling or network creation authority.
static int restrict_panel(int broker) {
    unsigned id=win.win_id;
    int write_files=broker && (id==EDIT || id==11 || id==12 || id==14 || id==15 || id==18);
    int read_files=broker && id!=5 && id!=6 && id!=7;
    struct rlimit files={32,32}, memory={96*1024*1024,96*1024*1024};
    if (setrlimit(RLIMIT_NOFILE,&files) || setrlimit(RLIMIT_AS,&memory) ||
        prctl(PR_SET_DUMPABLE,0) || prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)) return -1;
#define RULE(n,allow) BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_##n,0,1), \
                      BPF_STMT(BPF_RET|BPF_K,(allow)?SECCOMP_RET_ALLOW:SECCOMP_RET_ERRNO|EPERM)
#define STD(n) RULE(n,1)
    struct sock_filter ins[]={
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,arch)),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,AUDIT_ARCH_AARCH64,1,0),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,nr)),
        STD(read),STD(write),STD(close),STD(sendto),STD(recvfrom),STD(recvmsg),STD(ppoll),
        STD(exit_group),STD(exit),STD(mmap),STD(munmap),STD(mremap),STD(madvise),STD(brk),
        STD(clock_gettime),STD(futex),STD(rt_sigreturn),STD(getpid),STD(gettid),STD(getrandom),
        RULE(statfs,broker && (id==26 || id==27)),
        RULE(sysinfo,broker && (id==7 || id==10)),RULE(pread64,broker && id==7),
        RULE(getdents64,broker && (id==TRACKER || id==8 || id==9)),
        RULE(newfstatat,read_files),RULE(fstat,read_files),RULE(geteuid,read_files),
        RULE(fcntl,read_files),RULE(lseek,read_files),RULE(flock,write_files),
        RULE(renameat2,write_files),RULE(fsync,write_files),RULE(unlinkat,write_files),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_openat,1,0),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|EPERM),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,args[2])),
        BPF_STMT(BPF_ALU|BPF_AND|BPF_K,O_ACCMODE|O_CREAT|O_TRUNC|O_EXCL|O_APPEND),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,O_RDONLY,0,1),
        BPF_STMT(BPF_RET|BPF_K,read_files?SECCOMP_RET_ALLOW:SECCOMP_RET_ERRNO|EPERM),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,O_WRONLY|O_CREAT|O_EXCL,0,1),
        BPF_STMT(BPF_RET|BPF_K,write_files?SECCOMP_RET_ALLOW:SECCOMP_RET_ERRNO|EPERM),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|EPERM)
    };
    struct sock_fprog program={.len=sizeof ins/sizeof *ins,.filter=ins};
    return prctl(PR_SET_SECCOMP,SECCOMP_MODE_FILTER,&program);
}

static int night;
int rbd_look(void) { return night; }
int rbd_connect(void) {
    uint32_t size[2];
    if (recv(3,&size,sizeof size,MSG_TRUNC)!=sizeof size || size[1]>1 || fcntl(3,F_SETFD,FD_CLOEXEC) ||
        rbd_accept(&win,3,size[0]&65535,size[0]>>16) || win.win_id>27) return -1;
    night=size[1];
    const char *names[]={"","Tracker","StyledEdit","Terminal","DeskCalc",
        "Clock","Calendar","Activity","Tasks","Power","Doctor","Preferences","Keymap",
        "FontBook","Notes","People","Diff","HexView","Expander","Viewer","Screenshot","Media","AgentScreens","To-Do","Updates","Logs","Drive Setup","Disk Usage"};
    prctl(PR_SET_NAME,names[win.win_id]);
    if (prctl(PR_SET_DUMPABLE,0) || attach_service() || restrict_panel(0)) return -1;
    if (open("/dev/null",O_RDONLY)!=-1 || errno!=EPERM ||
        syscall(SYS_kill,getpid(),0)!=-1 || errno!=EPERM ||
        socket(AF_UNIX,SOCK_STREAM,0)!=-1 || errno!=EPERM) return -1;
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
    strcpy(node.name,win.win_id<=CALC?names[win.win_id]:"Content");
    if (preference) node.flags|=RBD_FLAG_OPTION;
    if (dirty) node.flags|=RBD_FLAG_NOTICE;
    if (dirty) strcat(node.name,dirty<0?" (attention)":" (modified)");
    memcpy(rbd_win_back_pixels(&win),data,len);
    nodes[0]=node;
    if (rbd_win_publish_tree(&win,nodes,count+1) || rbd_win_commit(&win)) return -1;
    return rbd_win_wait_release(&win,5000);
}

int rbd_wait(uint8_t *data,size_t cap) {
    struct { RbdWireHdr h; uint8_t data[96]; } msg;
    static int hidden;
    if (!hidden && tick>=0) {
        struct pollfd f[2]={{3,POLLIN,0},{tick,POLLIN,0}};
        if (poll(f,2,-1)<=0) return -1;
        if (!f[0].revents) {
            uint64_t count;
            if (read(tick,&count,sizeof count)!=sizeof count) return -1;
            memcpy(data,"tick",4);
            return 4;
        }
    }
    if (!hidden && (win.win_id==5 || (win.win_id==7 && !paused))) {
        struct pollfd f={3,POLLIN,0};
        if (!poll(&f,1,win.win_id==5?1000:2000)) { memcpy(data,"refresh",7); return 7; }
    }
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
    if (msg.h.len==4 && (!memcmp(msg.data,"hide",4) || !memcmp(msg.data,"show",4))) {
        hidden=msg.data[0]=='h';
        if (hidden || paused) return 0;
        memcpy(data,"refresh",7); return 7;
    }
    memcpy(data,msg.data,msg.h.len);
    return msg.h.len;
}

// Public places only, including their actual file types. Report truncation explicitly.
static int by_name(const void *a,const void *b) { return strcmp(a,b); }
struct listing { char path[16], filter[129]; unsigned page; };
static int places_list(const struct listing *q,char *dst) {
    const char *places[]={"/","/usr","/usr/bin","/etc","/home","/lib"};
    const char *path=NULL;
    if (win.win_id!=TRACKER || q->path[15] || q->filter[128] || q->page>65535) return -1;
    unsigned skip=64*q->page;
    for (size_t i=0;i<sizeof places/sizeof *places;i++)
        if (!strcmp(q->path,places[i])) path=places[i];
    if (!path) return -1;
    int fd=open(path,O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (fd<0) return -1;
    DIR *d=fdopendir(fd);
    if (!d) { close(fd); return -1; }
    memset(dst,0,LIMIT);
    int count=0,more=0;
    for (;;) {
        errno=0;
        struct dirent *e=readdir(d);
        if (!e) { if (errno) count=-1; break; }
        const char *s=e->d_name;
        if (*s=='.' || !strcasestr(s,q->filter)) continue;
        size_t n=strlen(s);
        if (n>61) { more|=2; continue; }
        int ok=1;
        for (size_t i=0;i<n;i++) if (s[i]<32 || s[i]>126) ok=0;
        if (!ok) { more|=2; continue; }
        if (skip) { skip--; continue; }
        if (count==64) { more|=1; break; }
        char *p=dst+count++*64;
        memcpy(p,s,n);
        p[62]=n; p[63]=e->d_type==DT_DIR?1:e->d_type==DT_LNK?2:e->d_type==DT_REG?3:0;
    }
    closedir(d);
    if (count<0) return -1;
    qsort(dst,count,64,by_name);
    return count+more*256;
}

// All cooperating writers take the same nonblocking directory lock. Keep
// the last observed content so a delayed save cannot clobber another edit.
static int document(const char *name,int save,unsigned char *data,size_t len) {
    static unsigned char previous[LIMIT];
    static int seen=-7;
    int d=notes_dir(),rc=-1;
    if (d<0) return -1;
    if (flock(d,LOCK_EX|LOCK_NB)) goto end;
    unsigned char buf[LIMIT];
    int n=private_read(d,name,buf,LIMIT);
    if (n<0 && n!=-6) goto end;
    if (save && (seen!=n || (n>0 && memcmp(previous,buf,n)))) { rc=-5; goto end; }
    if (!save) {
        if (n>0) memcpy(data,buf,n);
        len=n>0?(size_t)n:0;
    }
    for (size_t i=0;i<len;i++) if (data[i]!=10 && (data[i]<32 || data[i]>126)) goto end;
    rc=save?publish(d,name,data,len,n==-6):(int)len;
    if (rc>=0 || rc==-2) {
        seen=save?(int)len:n;
        memcpy(previous,data,len);
    }
end:
    close(d);
    return rc;
}

// One fixed diagnostic per PTY. No shell expansion, environment input, or general command execution.
static int diagnostic(const char *cmd,size_t len,char *dst,size_t cap) {
    const char *tools[]={"uname","date","id","uptime","whoami"};
    if (win.win_id!=TERM || !cap || cap>4096) return -1;
    const char *name=NULL;
    for (size_t i=0;i<sizeof tools/sizeof *tools;i++)
        if (len==strlen(tools[i]) && !memcmp(cmd,tools[i],len)) name=tools[i];
    if (!name) return -1;
    // The launcher verifies the sibling rboxb/ bundle. Pin the executable
    // before creating the PTY and never fall back to PATH or host utilities.
    char path[4096];
    ssize_t npath=readlink("/proc/self/exe",path,sizeof path-8);
    if (npath<=0 || npath>=(ssize_t)sizeof path-8) return -1;
    path[npath]=0;
    char *base=strrchr(path,'/');
    if (!base) return -1;
    strcpy(base+1,"rboxb");
    int d=open(path,O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (d<0) return -1;
    struct stat st;
    int exe=fstat(d,&st) || st.st_uid || (st.st_mode&022)?-1:openat(d,name,O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    close(d);
    if (exe<0) return -1;
    if (fstat(exe,&st) || !S_ISREG(st.st_mode) || st.st_uid || (st.st_mode&06022)) { close(exe); return -1; }
    int fd;
    pid_t parent=getpid(), pid=forkpty(&fd,NULL,NULL,NULL);
    if (!pid) {
        alarm(2);
        if (prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=parent) _exit(126);
        fexecve(exe,(char *const[]){(char *)name,!strcmp(name,"uname")?"-srm":NULL,NULL},(char *const[]){"LC_ALL=C",NULL});
        _exit(127);
    }
    close(exe);
    if (pid<0) return -1;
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

// Fixed, read-only /proc snapshot. Never read command arguments or environments.
struct task { uint32_t pid,rss,anon; uint16_t threads,uid; char name[15],state; };
_Static_assert(sizeof(struct task)==32,"Tasks record");
static int tasks(char *dst) {
    DIR *root=opendir("/proc");
    if (!root) return -1;
    struct task rows[127];
    uint64_t meta[4]={0,0,display_time(),0}; // readable, unavailable, time, threads
    size_t count=0;
    struct dirent *e;
    while ((e=readdir(root))) {
        const char *s=e->d_name;
        if (!*s || strlen(s)>10 || strspn(s,"0123456789")!=strlen(s)) continue;
        char path[32],buf[4096];
        snprintf(path,sizeof path,"%.10s/status",s);
        int fd=openat(dirfd(root),path,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
        if (fd<0) { meta[1]++; continue; }
        ssize_t n=read(fd,buf,sizeof buf-1);
        close(fd);
        if (n<=0) { meta[1]++; continue; }
        buf[n]=0;
        struct task row={.uid=UINT16_MAX};
        char *rest=buf,*line;
        while ((line=strsep(&rest,"\n"))) {
            if (!strncmp(line,"Name:\t",6)) {
                for (int j=0;j<15 && line[6+j];j++) {
                    unsigned char ch=line[6+j];
                    row.name[j]=ch>=32 && ch<127?ch:'?';
                }
            } else if (!strncmp(line,"Pid:",4)) row.pid=strtoul(line+4,NULL,10);
            else if (!strncmp(line,"VmRSS:",6)) row.rss=strtoul(line+6,NULL,10);
            else if (!strncmp(line,"RssAnon:",8)) row.anon=strtoul(line+8,NULL,10);
            else if (!strncmp(line,"State:\t",7) && line[7]) row.state=line[7];
            else if (!strncmp(line,"Uid:",4)) {
                unsigned long uid=strtoul(line+4,NULL,10);
                if (uid<UINT16_MAX) row.uid=uid;
            } else if (!strncmp(line,"Threads:",8)) {
                unsigned long threads=strtoul(line+8,NULL,10);
                if (threads<UINT16_MAX) row.threads=threads;
            }
        }
        if (!row.pid || !row.threads) { meta[1]++; continue; }
        meta[0]++;
        meta[3]+=row.threads;
        if (count<127) rows[count++]=row;
        else {
            size_t least=0;
            for (size_t i=1;i<count;i++) if (rows[i].rss<rows[least].rss) least=i;
            if (row.rss>rows[least].rss) rows[least]=row;
        }
    }
    closedir(root);
    memcpy(dst,meta,sizeof meta);
    memcpy(dst+sizeof meta,rows,count*sizeof *rows);
    return sizeof meta+count*sizeof *rows;
}

// Ship only local, explicitly named mount points and capacity counters.
struct volume { uint64_t size,free,available,files; char name[16],type[16],path[32]; };
_Static_assert(sizeof(struct volume)==96,"Storage record");
static int storage(unsigned char *out) {
    FILE *f=setmntent("/proc/self/mounts","re");
    if (!f) return -1;
    struct mntent m;
    char buf[2048];
    int used=0;
    while (used<8*96 && getmntent_r(f,&m,buf,sizeof buf)) {
        const char *p=m.mnt_dir;
        if (strcmp(p,"/") && strcmp(p,"/media/boot") && strcmp(p,"/run") && strcmp(p,"/dev/shm") &&
            strcmp(p,"/tmp") && strcmp(p,"/var/lib/rboxb-desktop/store")) continue;
        struct statvfs v;
        if (statvfs(p,&v) || !v.f_blocks || !v.f_frsize || v.f_blocks>UINT64_MAX/v.f_frsize ||
            v.f_bfree>v.f_blocks || v.f_bavail>v.f_bfree || v.f_ffree>v.f_files) continue;
        struct volume row={v.f_blocks*v.f_frsize/1024,v.f_bfree*v.f_frsize/1024,
            v.f_bavail*v.f_frsize/1024,v.f_files-v.f_ffree,{0},{0},{0}};
        if (!row.size) continue;
        snprintf(row.name,sizeof row.name,"%.15s",strrchr(m.mnt_fsname,'/')?strrchr(m.mnt_fsname,'/')+1:m.mnt_fsname);
        snprintf(row.type,sizeof row.type,"%.15s",m.mnt_type);
        snprintf(row.path,sizeof row.path,"%.31s",p);
        memcpy(out+used,&row,sizeof row);
        used+=sizeof row;
    }
    endmntent(f);
    return used?used:-1;
}

static int nnp;
static char identity[144];
static int fetch(unsigned id,const char *cmd,unsigned char *out) {
    char *dst=(char *)out;
    if (id==21 && !strcmp(cmd,"play")) {
        int d=notes_dir();
        if (d<0) return -1;
        int rc=media_start(d,tick);
        close(d); return rc;
    }
    if (id==5 || id==6) {
        time_t t=display_time();
        if (t<0 || t>=253402300800L) return -1;
        memcpy(out,&t,sizeof t);
        out[8]=getenv("RBD_TIME_BASE")!=NULL;
        return 9;
    }
    if (id==7 || id==10) {
        struct sysinfo s;
        if (sysinfo(&s)) return -1;
        if (id==7) {
            struct {
                struct metrics live;
                uint64_t ram[FIELDS],loads[3],threads,uptime,utc;
            } stats={.threads=s.procs,.uptime=s.uptime,.utc=display_time()};
            measure(&stats.live,&counters,stats.ram);
            for (int i=0;i<3;i++) stats.loads[i]=(s.loads[i]*100+32768)>>16;
            memcpy(out,&stats,sizeof stats);
            return sizeof stats;
        }
        int d=notes_dir();
        if (d>=0) close(d);
        return snprintf(dst,LIMIT,"Session access    %s\nNo new privileges    %s\n"
            "Doctor service    Syscall filter active\nPrivate document directory    %s\n"
            "Service process    %ld\nAvailable swap    %lu MiB\nSystem clock    %s",
            identity,nnp==1?"yes":"no",d>=0?"ready":"unavailable",
            (long)getpid(),(s.freeswap*s.mem_unit)>>20,time(NULL)<1577836800?"check date":"set");
    }
    if (id==8) return tasks(dst);
    if (id==26 || id==27) return storage(out);
    if (id==9) {
        char ch=0;
        int fd=open("/sys/class/net/usb0/carrier",O_RDONLY|O_CLOEXEC);
        if (fd>=0) { if (read(fd,&ch,1)!=1) ch=0; close(fd); }
        int used=snprintf(dst,LIMIT,"USB link    %s\n",ch=='1'?"connected":ch=='0'?"down":"unavailable");
        DIR *ps=opendir("/sys/class/power_supply");
        if (ps) {
            struct dirent *e;
            while (used<LIMIT-100 && (e=readdir(ps))) {
                if (*e->d_name=='.' || strlen(e->d_name)>40) continue;
                char file[96],value[8]={0};
                snprintf(file,sizeof file,"%.40s/capacity",e->d_name);
                int f=openat(dirfd(ps),file,O_RDONLY|O_CLOEXEC);
                if (f<0) continue;
                ssize_t n=read(f,value,7); close(f);
                if (n>0) used+=snprintf(dst+used,LIMIT-used,"%s    %d%%\n",e->d_name,atoi(value));
            }
            closedir(ps);
        }
        if (!strchr(dst,'%' )) used+=snprintf(dst+used,LIMIT-used,"No battery telemetry");
        return used;
    }
    if (id==11 || id==12) {
        if (!strcmp(cmd,"toggle")) {
            unsigned char next=!saved_setting(id);
            int d=notes_dir();
            if (d<0) return -1;
            int rc=publish(d,setting_file(id),&next,1,0);
            close(d);
            if (rc) return rc;
        }
        out[0]=saved_setting(id); return 1;
    }
    if (id==16 || id==17 || id==18) {
        int d=notes_dir();
        if (d<0) return -1;
        int n=private_read(d,id==18?"Inbox.tar":id==16 && !strcmp(cmd,"other")?"Notes.txt":"Note.txt",out,LIMIT);
        close(d); return n;
    }
    return -1;
}

// One private request channel per role. Bound both directions and never
// accept file descriptors from the renderer. The desktop never waits here.
static int service=-1;
enum { LIST=1, RUN, LOAD, SAVE, FETCH, RECOVER, EXPAND, IMAGE };
struct message { int op; unsigned char data[LIMIT]; };

static int serve(struct message *m,size_t n) {
    char cmd[97]={0};
    if ((m->op==RECOVER && win.win_id==EDIT) || (m->op==EXPAND && win.win_id==18)) {
        int d=notes_dir();
        if (d<0) return -1;
        int rc=publish(d,m->op==EXPAND?"Expanded.txt":"Recovered.txt",m->data,n,1);
        close(d);
        return rc;
    }
    if (m->op==SAVE || m->op==LOAD) {
        const char *name=win.win_id==EDIT?"Note.txt":win.win_id==14?"Notes.txt":win.win_id==15?"People.txt":NULL;
        if (!name || (m->op==LOAD && n)) return -1;
        return document(name,m->op==SAVE,m->data,n);
    }
    if (m->op==LIST) {
        struct listing q;
        if (n!=sizeof q) return -1;
        memcpy(&q,m->data,n);
        return places_list(&q,(char *)m->data);
    }
    if (n>=sizeof cmd) return -1;
    memcpy(cmd,m->data,n);
    if (m->op==FETCH && !memchr(cmd,0,n)) return fetch(win.win_id,cmd,m->data);
    if (m->op==RUN) return diagnostic(cmd,n,(char *)m->data,LIMIT);
    return -1;
}

static int attach_service(void) {
    if (win.win_id==CALC || win.win_id==13 || win.win_id==20 || (win.win_id>=22 && win.win_id<=25)) return 0;
    if (win.win_id==21 && (tick=eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK))<0) return -1;
    int s[2];
    if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,s)) return -1;
    pid_t owner=getpid(),child=fork();
    if (child<0) return -1;
    if (child) {
        close(s[1]);
        service=s[0];
        struct timeval t={4,0};
        return setsockopt(service,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t);
    }
    if (prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=owner || dup2(s[1],3)!=3 ||
        fcntl(3,F_SETFD,FD_CLOEXEC)) _exit(1);
    if (tick>=0) {
        if (dup2(tick,4)!=4) _exit(1);
        tick=4;
    }
    if (syscall(SYS_close_range,tick<0?4u:5u,~0u,0u)) _exit(1);
    prctl(PR_SET_NAME,"rbd-service");
    nnp=prctl(PR_GET_NO_NEW_PRIVS,0,0,0,0);
    if (win.win_id==7) counters_open(&counters,1);
    if (win.win_id==10) {
        gid_t groups[8];
        int n=getgroups(8,groups);
        int len=snprintf(identity,sizeof identity,"UID %u    GID %u    Groups",geteuid(),getegid());
        for (int i=0;i<n;i++) len+=snprintf(identity+len,sizeof identity-len," %u",groups[i]);
        if (n<=0) snprintf(identity+len,sizeof identity-len,"%s",n<0?" unavailable":" none");
    }
    if (win.win_id!=TERM && win.win_id!=21 && restrict_panel(1)) _exit(1);
    for (;;) {
        struct message m={0};
        ssize_t n=recv(3,&m,sizeof m,MSG_TRUNC);
        if (n<(ssize_t)sizeof m.op || n>(ssize_t)sizeof m) _exit(0);
        if (m.op==IMAGE && n==sizeof m.op && (win.win_id==19 || win.win_id==21)) {
            static unsigned char pic[HEADER+RGB_BYTES];
            int pos=-1;
            if (win.win_id==21) pos=media_read(pic+HEADER);
            else {
                int d=notes_dir();
                if (d>=0) {
                    if (private_read(d,"Capture.ppm",pic,sizeof pic)==sizeof pic &&
                        !memcmp(pic,PPM,HEADER)) pos=0;
                    close(d);
                }
            }
            memcpy(pic+HEADER-sizeof pos,&pos,sizeof pos);
            size_t len=sizeof pos+(pos>=0?RGB_BYTES:0);
            if (send(3,pic+HEADER-sizeof pos,len,MSG_NOSIGNAL)!=(ssize_t)len) _exit(1);
            continue;
        }
        int op=m.op;
        m.op=serve(&m,n-sizeof m.op);
        size_t size=sizeof m.op;
        if (m.op>0) size+=op==LIST?LIMIT:m.op;
        if (size>sizeof m || send(3,&m,size,MSG_NOSIGNAL)!=(ssize_t)size) _exit(1);
    }
}

static int request(int op,const void *input,size_t n,void *out,size_t cap) {
    if (service<0 || n>LIMIT || cap!=LIMIT || (!out && op!=EXPAND)) return -1;
    struct message m={.op=op};
    if (n) memcpy(m.data,input,n);
    size_t size=sizeof op+n;
    if (send(service,&m,size,MSG_NOSIGNAL|MSG_DONTWAIT)!=(ssize_t)size) return -1;
    ssize_t got=recv(service,&m,sizeof m,MSG_TRUNC);
    if (got<(ssize_t)sizeof op || got>(ssize_t)sizeof m) {
        close(service); service=-1; return -1;
    }
    if (m.op>0) {
        if (!out || got-sizeof op!=(size_t)(op==LIST?LIMIT:m.op)) return -1;
        memcpy(out,m.data,got-sizeof op);
    }
    return m.op;
}

int rbd_files(const char *cmd,size_t n,const char *filter,size_t len,unsigned page,void *out,size_t cap) {
    struct listing q={.page=page};
    if (n>=sizeof q.path || len>=sizeof q.filter || cap!=LIMIT) return -1;
    memcpy(q.path,cmd,n);
    if (len) memcpy(q.filter,filter,len);
    return request(LIST,&q,sizeof q,out,cap);
}
int rbd_tool(const char *cmd,size_t n,void *out,size_t cap) {
    return request(RUN,cmd,n,out,cap);
}
int rbd_note(int save,void *buf,size_t cap,size_t n) {
    return request(save==2?RECOVER:save?SAVE:LOAD,buf,save?n:0,buf,cap);
}

int rbd_extract(const void *bytes,size_t n) {
    return request(EXPAND,bytes,n,NULL,LIMIT);
}

int rbd_frame(void *bytes,size_t n) {
    int op=IMAGE,pos;
    struct iovec v[]={{&pos,sizeof pos},{bytes,n}};
    struct msghdr msg={.msg_iov=v,.msg_iovlen=2};
    if (service<0 || n!=RGB_BYTES ||
        send(service,&op,sizeof op,MSG_NOSIGNAL|MSG_DONTWAIT)!=sizeof op ||
        recvmsg(service,&msg,MSG_TRUNC)!=(ssize_t)(sizeof pos+n)) return -1;
    return pos;
}

int rbd_fetch(const char *cmd,size_t n,void *out,size_t cap) {
    int r=request(FETCH,cmd,n,out,cap);
    if (win.win_id==7 && r>0) {
        if (n==5 && !memcmp(cmd,"pause",5)) paused=1;
        if (n==6 && !memcmp(cmd,"resume",6)) paused=0;
    }
    if ((win.win_id==11 || win.win_id==12) && r==1) preference=*(unsigned char *)out==1;
    return r;
}
