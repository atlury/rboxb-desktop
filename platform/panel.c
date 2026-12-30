// Linux operations for native Blood applications. No desktop or global command socket.
#define _GNU_SOURCE
#include "session.h"
#include "client-abi/rbd_scene.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <pty.h>
#include <signal.h>
#include <stddef.h>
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
#include "panel_refresh.h"
#include "counters.h"
static struct counters counters;
#include <sys/sysinfo.h>
#include <sys/statvfs.h>
#include <mntent.h>
// Descriptor-only stat for Blood and the ABI. libc may implement fstat with
// a path-taking call, which the renderer deliberately cannot make.
int __wrap_fstat(int fd,struct stat *st);
int __wrap_fstat(int fd,struct stat *st) { return syscall(SYS_fstat,fd,st); }

static RbdClientWin win;
#include <sys/eventfd.h>
static int tick=-1,work=-1,sound=-1;
static unsigned preference,paused;
static int64_t refresh_due;

static int attach_service(void);
#include "policy.h"
static int appearance;
#include "actions.h"
int rbd_look(void) { return appearance; }
int rbd_connect(void) {
    uint32_t size[2];
    if (TEMP_FAILURE_RETRY(recv(3,&size,sizeof size,MSG_TRUNC))!=sizeof size || size[1]>3 || fcntl(3,F_SETFD,FD_CLOEXEC) ||
        rbd_accept(&win,3,size[0]&65535,size[0]>>16) || win.win_id>APP_DISK) return -1;
    appearance=size[1];
#define RBD_NAME(key,title) title,
    static const char *const names[]={"",RBD_APPS(RBD_NAME)};
#undef RBD_NAME
    prctl(PR_SET_NAME,names[win.win_id]);
    if (prctl(PR_SET_DUMPABLE,0) || signal(SIGCHLD,SIG_IGN)==SIG_ERR) return -1;
    int role=attach_service();
    if (role) return role;
    start_actions();
    if (restrict_panel(0)) return -1;
    if (open("/dev/null",O_RDONLY)!=-1 || errno!=EPERM ||
        syscall(SYS_kill,getpid(),0)!=-1 || errno!=EPERM ||
        socket(AF_UNIX,SOCK_STREAM,0)!=-1 || errno!=EPERM) return -1;
    return win.win_id;
}

int rbd_size(void) { return win.width+win.height*65536; }

_Static_assert(PANEL_NODES==48,"Blood control budget");
static RbdNode nodes[PANEL_NODES];
static char commands[PANEL_NODES][96];
static unsigned count;
static char display[128];

int rbd_display(const char *value,size_t len,int x,int y,int r,int b) {
    if (len>sizeof display || x<0 || y<0 || x>=r || y>=b ||
        r>(int)win.width || b>(int)win.height) return -1;
    nodes[0]=(RbdNode){.role=RBD_ROLE_FIELD,.flags=RBD_FLAG_VISIBLE|RBD_FLAG_ENABLED,
                       .subtree_len=1,.x1=x,.y1=y,.x2=r,.y2=b};
    if (len && (appearance&2)) memcpy(display,value,len);
    return 0;
}

int rbd_button_action(const char *name,size_t n,const char *cmd,size_t len,unsigned role,unsigned state,int x,int y,int r,int b) {
    if (!n && !len) { count=0; nodes[0]=(RbdNode){0}; memset(display,0,sizeof display); return 0; }
    if (count>=PANEL_NODES-1 || !n || n>=32 || (len!=0)!=!!(state&RBD_FLAG_ENABLED) || len>=96 || x<0 || y<0 ||
        x>=r || y>=b || r>(int)win.width || b>(int)win.height) return -1;
    RbdNode *a=&nodes[++count];
    *a=(RbdNode){.role=role,.flags=RBD_FLAG_VISIBLE|state,
                 .subtree_len=1,.x1=x,.y1=y,.x2=r,.y2=b};
    if (len==6 && !memcmp(cmd,"switch",6)) a->flags|=RBD_FLAG_SWITCH;
    memcpy(a->name,name,n);
    if (len) memcpy(commands[count],cmd,len);
    commands[count][len]=0;
    return 0;
}

// Transfer ownership exactly once per accepted surface. Blood holds the linear
// descriptor and mapping through the last release, including resize and exit.
int rbd_take(void) {
    if (win.pending || !win.size) return -1;
    int fd=win.memfd[0];
    win.memfd[0]=-1;
    return fd;
}

int rbd_trim(void) {
    if (!win.size || win.pending) return -1;
    (void)madvise(win.pixels[0],win.size,MADV_REMOVE);
    return 0;
}

int rbd_post(int dirty,const uint8_t *plan,size_t n) {
    if (win.memfd[0]>=0 || !win.size || win.pending) return -1;
    // Native panels wait for the matching release before reuse. Leave slot 1 untouched.
    win.back=0;
    const char *names[]={"","Location","Note","Command","Expression"};
    RbdNode node={.role=RBD_ROLE_LABEL,.flags=RBD_FLAG_VISIBLE,.subtree_len=1,
                  .x2=win.width,.y2=win.height};
    if (appearance&2) {
        if (win.size<RBD_DRAW_HEADER) return -1;
        uint32_t len=n<=RBD_DRAW_LIMIT && n<=win.size-RBD_DRAW_HEADER?n:0;
        memcpy(win.pixels[0],&len,4);
        memcpy(win.pixels[0]+4,display,sizeof display);
        if (len) memcpy(win.pixels[0]+RBD_DRAW_HEADER,plan,len);
    } else if (n) return -1;
    if (nodes[0].role) node=nodes[0];
    strcpy(node.name,win.win_id<=APP_CALC?names[win.win_id]:"Content");
    if (preference) node.flags|=RBD_FLAG_OPTION;
    if (dirty) node.flags|=RBD_FLAG_NOTICE;
    if (dirty) strcat(node.name,dirty<0?" (attention)":" (modified)");
    nodes[0]=node;
    if (rbd_win_publish_tree(&win,nodes,count+1) || rbd_win_commit(&win)) return -1;
    return rbd_win_wait_release(&win,5000);
}

int rbd_wait(uint8_t *data,size_t cap) {
    struct { RbdWireHdr h; uint8_t data[96]; } msg;
    static int hidden,after_tick,after_refresh;
    if (!data || cap<7) return -1;
    if (pending_until || (usb_view && watch>=0 && !hidden)) {
        int event=operation_event();
        if (event<=0) return event;
        if (event==1 || event==2) {
            memcpy(data,event==1?"result":"hotusb",6);return 6;
        }
    }
    if (!hidden && tick>=0) {
        struct pollfd f[2]={{3,POLLIN,0},{tick,POLLIN,0}};
        if (TEMP_FAILURE_RETRY(poll(f,2,-1))<=0) return -1;
        if (f[1].revents&(POLLERR|POLLHUP|POLLNVAL)) return -1;
        if (panel_take_tick(f[0].revents,f[1].revents,after_tick)) {
            after_tick=1;
            uint64_t count;
            if (TEMP_FAILURE_RETRY(read(tick,&count,sizeof count))!=sizeof count) return -1;
            memcpy(data,"tick",4);
            return 4;
        }
        after_tick=0;
    }
    if (!hidden && (win.win_id==APP_CLOCK || (win.win_id==APP_ACTIVITY && !paused))) {
        // A repaint can itself consume a full period. Give waiting input
        // one turn before checking the next refresh deadline in that case.
        int ready=0;
        if (after_refresh) {
            struct pollfd input={3,POLLIN,0};
            ready=TEMP_FAILURE_RETRY(poll(&input,1,0));
            after_refresh=0;
        }
        if (!ready) ready=panel_wait_input(3,win.win_id==APP_CLOCK?1000:2000,&refresh_due,deadline_ms);
        if (ready<0) return -1;
        if (!ready) { after_refresh=1; memcpy(data,"refresh",7); return 7; }
    }
    ssize_t n=TEMP_FAILURE_RETRY(recv(3,&msg,sizeof msg,MSG_TRUNC));
    if (n==sizeof msg.h && msg.h.magic==RBD_PROTO_MAGIC && msg.h.op==RBD_OP_RESIZE &&
        msg.h.win_id==win.win_id && msg.h.epoch && msg.h.epoch<=win.epoch) {
        RbdClientWin next;
        if (rbd_accept(&next,3,msg.h.len&65535,msg.h.len>>16)) return -1;
        RbdWireHdr ack={RBD_PROTO_MAGIC,RBD_OP_ACK,win.win_id,win.epoch,next.size};
        if (next.win_id!=win.win_id ||
            TEMP_FAILURE_RETRY(send(3,&ack,sizeof ack,MSG_NOSIGNAL))!=sizeof ack) {
            rbd_win_destroy(&next);
            return -1;
        }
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
    int typed=n>(ssize_t)sizeof msg.h && msg.h.op==RBD_OP_TYPED;
    if (n<=(ssize_t)sizeof msg.h || n>(ssize_t)sizeof msg ||
        msg.h.magic!=RBD_PROTO_MAGIC || (!typed && msg.h.op!=RBD_OP_INPUT) || msg.h.win_id!=win.win_id ||
        !msg.h.epoch || msg.h.epoch>win.epoch || msg.h.len>cap ||
        msg.h.len!=(size_t)n-sizeof msg.h) return -1;
    if (typed && msg.h.epoch!=win.epoch) return 0;
    if (msg.h.len==4 && (!memcmp(msg.data,"hide",4) || !memcmp(msg.data,"show",4))) {
        hidden=msg.data[0]=='h';
        refresh_due=0;
        if (hidden || paused) return 0;
        memcpy(data,"refresh",7); return 7;
    }
    memcpy(data,msg.data,msg.h.len);
    return msg.h.len;
}

struct listing { char path[16], filter[129]; unsigned page; };
_Static_assert(offsetof(struct listing,page)==148 && sizeof(struct listing)==152,"Tracker request");

static int plain_text(const unsigned char *data,size_t len) {
    if (len>LIMIT) return 0;
    for (size_t i=0;i<len;i++) if (data[i]!=10 && (data[i]<32 || data[i]>126)) return 0;
    return 1;
}

// All cooperating writers take the same nonblocking directory lock. Keep
// the last observed content so a delayed save cannot clobber another edit.
static int document(const char *name,int save,unsigned char *data,size_t len) {
    static unsigned char previous[LIMIT];
    static int seen=-7;
    int d=locked_notes(),rc=-1;
    if (d<0) return -1;
    unsigned char buf[LIMIT];
    int n=private_read(d,name,buf,LIMIT);
    if (n<0 && n!=-6) goto end;
    if (save && (seen!=n || (n>0 && memcmp(previous,buf,n)))) { rc=-5; goto end; }
    if (!save) {
        if (n>0) memcpy(data,buf,n);
        len=n>0?(size_t)n:0;
    }
    if (!plain_text(data,len)) goto end;
    rc=save?publish(d,name,data,len,n==-6):(int)len;
    if (rc>=0 || rc==-2) {
        seen=save?(int)len:n;
        memcpy(previous,data,len);
    }
end:
    close(d);
    return rc;
}

// Pin all five inputs while the service still has its private startup descriptor layout.
static const char *const tools[]={"uname","date","id","uptime","whoami"};
static int pin_tools(void) {
    char path[4096];
    ssize_t n=readlink("/proc/self/exe",path,sizeof path-8);
    if (n<=0 || n>=(ssize_t)sizeof path-8) return -1;
    path[n]=0;
    char *base=strrchr(path,'/');
    if (!base) return -1;
    strcpy(base+1,"rboxb");
    int d=open(path,O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    struct stat st;
    if (d!=4 || fstat(d,&st) || st.st_uid || (st.st_mode&022)) return -1;
    for (int i=0;i<5;i++) {
        int fd=openat(d,tools[i],O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
        if (fd!=5+i || fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_uid ||
            st.st_nlink!=1 || (st.st_mode&06022) || !(st.st_mode&0111)) return -1;
    }
    return close(d);
}

static int64_t deadline_ms(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return -1;
    return t.tv_sec*1000LL+t.tv_nsec/1000000;
}

static int wait_before(struct pollfd *fd,int64_t end) {
    for (;;) {
        int64_t now=deadline_ms();
        if (now<0 || now>=end) return 0;
        int n=poll(fd,1,end-now);
        if (n>=0 || errno!=EINTR) return n;
    }
}

static int run_pinned(unsigned i,char *dst,size_t cap) {
    const char *name=tools[i];
    int exe=5+i;
    int fd;
    int64_t start=deadline_ms();
    if (start<0) return -1;
    pid_t parent=getpid(), pid=forkpty(&fd,NULL,NULL,NULL);
    if (!pid) {
        alarm(2);
        if (prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=parent) _exit(126);
        fexecve(exe,(char *const[]){(char *)name,!strcmp(name,"uname")?"-srm":NULL,NULL},(char *const[]){"LC_ALL=C",NULL});
        _exit(127);
    }
    if (pid<0) return -1;
    int child=syscall(SYS_pidfd_open,pid,0),status,ok=0;
    if (child<0) _exit(1); // terminate the service so its child receives the parent-death signal
    int64_t end=start+2500;
    size_t n=0;
    struct pollfd f={fd,POLLIN,0};
    for (;;) {
        if (wait_before(&f,end)!=1) break;
        char extra;
        ssize_t k=TEMP_FAILURE_RETRY(read(fd,n==cap?&extra:dst+n,n==cap?1:cap-n));
        if (k<=0) { ok=!k || errno==EIO; break; }
        if (n==cap) break;
        n+=k;
    }
    close(fd);
    f=(struct pollfd){child,POLLIN,0};
    if (!ok || wait_before(&f,end)!=1) {
        ok=0;
        syscall(SYS_pidfd_send_signal,child,SIGKILL,NULL,0);
        int64_t now=deadline_ms();
        if (now<0 || wait_before(&f,now+250)!=1) _exit(1);
    }
    close(child);
    if (TEMP_FAILURE_RETRY(waitpid(pid,&status,WNOHANG))!=pid || !ok || !WIFEXITED(status) || WEXITSTATUS(status)) return -1;
    return n;
}

// The request parser has no launch syscalls or executable descriptors.
// Its private launcher accepts exactly one byte, never strings or arguments.
static int tool_port=-1;
static int start_tools(void) {
    int pair[2];
    if (signal(SIGCHLD,SIG_IGN)==SIG_ERR || socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair)) return -1;
    pid_t owner=getpid(),pid=fork();
    if (pid<0) {
        int saved=errno;
        close(pair[0]); close(pair[1]);
        errno=saved;
        return -1;
    }
    if (pid) { close(pair[1]);tool_port=pair[0];return 0; }
    if (signal(SIGCHLD,SIG_DFL)==SIG_ERR || prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=owner ||
        prctl(PR_SET_NAME,"rbd-tools") || dup3(pair[1],3,O_CLOEXEC)!=3 ||
        syscall(SYS_close_range,4u,~0u,0u) || pin_tools() || pin_execution(5,5) || restrict_panel(3)) _exit(1);
    for (;;) {
        unsigned char i;
        if (TEMP_FAILURE_RETRY(recv(3,&i,1,MSG_TRUNC))!=1 || i>=5) _exit(0);
        char data[LIMIT];
        int n=run_pinned(i,data,sizeof data);
        if (n<0) n=0;
        if (TEMP_FAILURE_RETRY(send(3,data,n,MSG_DONTWAIT|MSG_NOSIGNAL))!=n) _exit(1);
    }
}

static int diagnostic(const char *cmd,size_t len,char *dst,size_t cap) {
    if (win.win_id!=APP_TERM || tool_port<0 || cap!=LIMIT) return -1;
    unsigned char i=0;
    while (i<5 && (len!=strlen(tools[i]) || memcmp(cmd,tools[i],len))) i++;
    int64_t now=deadline_ms();
    if (i==5 || now<0) return -1;
    struct pollfd f={tool_port,POLLIN,0};
    if (TEMP_FAILURE_RETRY(send(tool_port,&i,1,MSG_NOSIGNAL|MSG_DONTWAIT))==1 && wait_before(&f,now+3000)==1) {
        ssize_t n=TEMP_FAILURE_RETRY(recv(tool_port,dst,cap,MSG_TRUNC|MSG_DONTWAIT));
        if (!n && !(f.revents&POLLHUP)) return -1;
        if (n>0 && (size_t)n<=cap) return n;
    }
    close(tool_port);tool_port=-1;
    return -1;
}

static DIR *directory(const char *path) {
    int fd=open(path,O_DIRECTORY|O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return NULL;
    DIR *dir=fdopendir(fd);
    if (!dir) close(fd);
    return dir;
}

// Ship only local, explicitly named mount points and capacity counters.
struct volume { uint64_t blocks,free,available,files; char name[16],type[16],path[32]; uint64_t unit; };
_Static_assert(sizeof(struct volume)==104,"Storage record");
static int storage(unsigned char *out) {
    int fd=open("/proc/self/mounts",O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return -1;
    FILE *f=fdopen(fd,"r");
    if (!f) { close(fd); return -1; }
    struct mntent m;
    char buf[2048];
    int used=0;
    while (used<8*(int)sizeof(struct volume) && getmntent_r(f,&m,buf,sizeof buf)) {
        const char *p=m.mnt_dir;
        if (strcmp(p,"/") && strcmp(p,"/media/boot") && strcmp(p,"/run") && strcmp(p,"/dev/shm") &&
            strcmp(p,"/tmp") && strcmp(p,"/var/lib/rboxb-desktop/store")) continue;
        // Stacked mounts share statvfs results. Keep the last label for each path.
        int slot=0;
        while (slot<used && strcmp((const char *)out+slot+offsetof(struct volume,path),p))
            slot+=sizeof(struct volume);
        struct statvfs v;
        if (statvfs(p,&v) || !v.f_blocks || v.f_ffree>v.f_files) continue;
        uint64_t unit=v.f_frsize?v.f_frsize:v.f_bsize;
        if (!unit) continue;
        struct volume row={v.f_blocks,v.f_bfree,v.f_bavail,v.f_files-v.f_ffree,{0},{0},{0},unit};
        snprintf(row.name,sizeof row.name,"%.15s",strrchr(m.mnt_fsname,'/')?strrchr(m.mnt_fsname,'/')+1:m.mnt_fsname);
        snprintf(row.type,sizeof row.type,"%.15s",m.mnt_type);
        snprintf(row.path,sizeof row.path,"%.31s",p);
        memcpy(out+slot,&row,sizeof row);
        if (slot==used) used+=sizeof row;
    }
    endmntent(f);
    return used?used:-1;
}

static int nnp;
static char identity[144];
static int fetch(unsigned id,const char *cmd,unsigned char *out) {
    char *dst=(char *)out;
    if (id==APP_MEDIA && strcmp(cmd,"play")) return media_adjust(cmd,out);
    if (id==APP_MEDIA) {
        int d=notes_dir();
        if (d<0) return -1;
        int rc=media_start(d,work);
        close(d); return rc;
    }
    if (id==APP_CLOCK || id==APP_CALENDAR) {
        int64_t t=display_seconds(out+8);
        if (t<0 || t>=253402300800L) return -1;
        memcpy(out,&t,sizeof t);
        return 9;
    }
    if (id==APP_ACTIVITY || id==APP_DOCTOR) {
        struct sysinfo s;
        if (sysinfo(&s)) return -1;
        if (id==APP_ACTIVITY) {
            struct {
                struct metrics live;
                uint64_t ram[FIELDS],loads[3],threads,uptime,utc;
            } stats={.threads=s.procs,.uptime=s.uptime,.utc=display_time()};
            _Static_assert(sizeof stats==200,"Activity wire layout");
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
    if (id==APP_DRIVE || id==APP_DISK) return storage(out);
    if (id==APP_POWER) {
        char ch=0;
        int fd=open("/sys/class/net/usb0/carrier",O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
        if (fd>=0) { if (TEMP_FAILURE_RETRY(read(fd,&ch,1))!=1) ch=0; close(fd); }
        int used=snprintf(dst,LIMIT,"USB link    %s\n",ch=='1'?"connected":ch=='0'?"down":"unavailable");
        DIR *ps=directory("/sys/class/power_supply");
        if (ps) {
            struct dirent *e;
            while (used<LIMIT-100 && (e=readdir(ps))) {
                if (*e->d_name=='.' || strlen(e->d_name)>40) continue;
                char file[96],value[8]={0};
                snprintf(file,sizeof file,"%.40s/capacity",e->d_name);
                int f=openat(dirfd(ps),file,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
                if (f<0) continue;
                ssize_t n=TEMP_FAILURE_RETRY(read(f,value,7)); close(f);
                if (n>0) {
                    size_t digits=strspn(value,"0123456789");
                    if (!digits || digits>3 || (digits!=(size_t)n && !(digits+1==(size_t)n && value[digits]=='\n'))) continue;
                    unsigned pct=strtoul(value,NULL,10);
                    if (pct<=100) used+=snprintf(dst+used,LIMIT-used,"%s    %u%%\n",e->d_name,pct);
                }
            }
            closedir(ps);
        }
        if (!strchr(dst,'%' )) used+=snprintf(dst+used,LIMIT-used,"No battery telemetry");
        return used;
    }
    if (id==APP_PREFS || id==APP_KEYMAP) {
        unsigned mask=!strcmp(cmd,"toggle");
        if (id==APP_KEYMAP && !strncmp(cmd,"input ",6) && cmd[6]>='0' && cmd[6]<='3' && !cmd[7])
            mask=2U<<(cmd[6]-'0');
        if (mask) {
            int d=locked_notes();
            if (d<0) return -1;
            const char *file=setting_file(id);
            int n=private_read(d,file,out,1);
            int rc=-1;
            if (n==-6 || (n==1 && out[0]<=(id==APP_KEYMAP?31:1))) {
                out[0]=(n==-6?0:out[0])^mask;
                rc=publish(d,file,out,1,n==-6);
            }
            close(d);
            if (rc==-2) { out[1]=1; return 2; } // visible, durability uncertain
            return rc?-1:1;
        }
        if (strcmp(cmd,"refresh")) return -1;
        out[0]=saved_setting(id); return 1;
    }
    if (id==APP_DIFF || id==APP_HEX) {
        int d=notes_dir();
        if (d<0) return -1;
        int n=private_read(d,id==APP_DIFF && !strcmp(cmd,"other")?"Notes.txt":"Note.txt",out,LIMIT);
        close(d); return n;
    }
    return -1;
}

// One private request channel per role. Bound both directions and never
// accept file descriptors from the renderer. The desktop never waits here.
static int service=-1;
enum { FRAME_CHUNK=960*10 };
_Static_assert(RGB_BYTES%FRAME_CHUNK==0,"complete frame packets");
enum { LIST=1, RUN, LOAD, SAVE, FETCH, RECOVER, IMAGE=8 };
struct message { int op; unsigned char data[LIMIT]; };

static int serve(struct message *m,size_t n) {
    char cmd[97]={0};
    if (n>LIMIT) return -1;
    const char *name=win.win_id==APP_EDIT?"Note.txt":win.win_id==APP_NOTES?"Notes.txt":win.win_id==APP_PEOPLE?"People.txt":NULL;
    if (m->op==RECOVER && name) {
        if (!plain_text(m->data,n)) return -1;
        int d=locked_notes();
        if (d<0) return -1;
        const char *target=win.win_id==APP_NOTES?"Recovered-Notes.txt":
                           win.win_id==APP_PEOPLE?"Recovered-People.txt":"Recovered.txt";
        int rc=publish(d,target,m->data,n,1);
        close(d);
        return rc;
    }
    if (m->op==SAVE || m->op==LOAD) {
        if (!name || (m->op==LOAD && n)) return -1;
        return document(name,m->op==SAVE,m->data,n);
    }
    if (n>=sizeof cmd) return -1;
    memcpy(cmd,m->data,n);
    if (m->op==FETCH && !memchr(cmd,0,n)) return fetch(win.win_id,cmd,m->data);
    if (m->op==RUN) return diagnostic(cmd,n,(char *)m->data,LIMIT);
    return -1;
}

static void *audio_loop(void *ready) {
    if (restrict_panel(1) || sem_post(ready)) _exit(1);
    media_loop(work,tick,sound);
    _exit(1);
}

static int attach_service(void) {
    if ((appearance&2) && win.win_id==APP_MEDIA) return 0;
    if (win.win_id==APP_EXPANDER || win.win_id==APP_CALC || win.win_id==APP_FONTBOOK || win.win_id==APP_SCREENSHOT || (win.win_id>=APP_AGENTS && win.win_id<=APP_LOGS)) return 0;
    if (win.win_id==APP_MEDIA && (tick=eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK))<0) return -1;
    int s[2];
    if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,s)) return -1;
    pid_t owner=getpid(),child=fork();
    if (child<0) { close(s[0]); close(s[1]); return -1; }
    if (child) {
        close(s[1]);
        service=s[0];
        struct timeval t={4,0};
        return setsockopt(service,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t);
    }
    if (signal(SIGCHLD,SIG_DFL)==SIG_ERR || prctl(PR_SET_PDEATHSIG,SIGKILL) ||
        getppid()!=owner || dup2(s[1],3)!=3 ||
        fcntl(3,F_SETFD,FD_CLOEXEC)) _exit(1);
    if (tick>=0) {
        if (dup2(tick,4)!=4) _exit(1);
        tick=4;
    }
    if (syscall(SYS_close_range,tick<0?4u:5u,~0u,0u)) _exit(1);
    struct timeval timeout={4,0};
    if (setsockopt(3,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof timeout)) _exit(1);
    prctl(PR_SET_NAME,"rbd-service");
    nnp=prctl(PR_GET_NO_NEW_PRIVS,0,0,0,0);
    if (win.win_id==APP_ACTIVITY) counters_open(&counters,1);
    if (win.win_id==APP_DOCTOR) {
        gid_t groups[8];
        int n=getgroups(8,groups);
        int len=snprintf(identity,sizeof identity,"UID %u    GID %u    Groups",geteuid(),getegid());
        for (int i=0;i<n;i++) len+=snprintf(identity+len,sizeof identity-len," %u",groups[i]);
        if (n<=0) snprintf(identity+len,sizeof identity-len,"%s",n<0?" unavailable":" none");
    }
    if (win.win_id==APP_MEDIA) {
        if (signal(SIGCHLD,SIG_IGN)==SIG_ERR) _exit(1);
        sound=audio_worker();
        pthread_t worker;
        work=eventfd(0,EFD_CLOEXEC);
        // Finish worker setup before installing the broker filter and
        // accepting the first command. Both threads set process limits.
        sem_t ready;
        if (work<0 || sem_init(&ready,0,0) || pthread_create(&worker,NULL,audio_loop,&ready) ||
            pthread_detach(worker) || TEMP_FAILURE_RETRY(sem_wait(&ready)) || sem_destroy(&ready)) _exit(1);
    }
    if ((win.win_id==APP_TERM && start_tools()) || restrict_panel(1)) _exit(1);
    if (win.win_id==APP_TASKS || win.win_id==APP_TRACKER) return 256+win.win_id;
    for (;;) {
        struct message m={0};
        ssize_t n=TEMP_FAILURE_RETRY(recv(3,&m,sizeof m,MSG_TRUNC));
        if (n<(ssize_t)sizeof m.op || n>(ssize_t)sizeof m) _exit(0);
        if (m.op==IMAGE && n==sizeof m.op && (win.win_id==APP_VIEWER || win.win_id==APP_MEDIA)) {
            static unsigned char pic[HEADER+RGB_BYTES];
            int pos=-1;
            if (win.win_id==APP_MEDIA) pos=media_read(pic+HEADER);
            else {
                int d=notes_dir();
                if (d>=0) {
                    if (private_read(d,"Capture.ppm",pic,sizeof pic)==sizeof pic &&
                        !memcmp(pic,PPM,HEADER)) pos=0;
                    close(d);
                }
            }
            if (TEMP_FAILURE_RETRY(send(3,&pos,sizeof pos,MSG_NOSIGNAL))!=sizeof pos) _exit(1);
            if (pos>=0) for (size_t off=0;off<RGB_BYTES;off+=FRAME_CHUNK)
                if (TEMP_FAILURE_RETRY(send(3,pic+HEADER+off,FRAME_CHUNK,MSG_NOSIGNAL))!=FRAME_CHUNK) _exit(1);
            continue;
        }
        m.op=serve(&m,n-sizeof m.op);
        size_t size=sizeof m.op;
        if (m.op>0) size+=m.op;
        if (size>sizeof m || TEMP_FAILURE_RETRY(send(3,&m,size,MSG_NOSIGNAL))!=(ssize_t)size) _exit(1);
    }
}

// The Blood readers inherit the same filtered broker socket and limits.
int rbd_observe(int reply,uint8_t *data,size_t cap) {
    int list=win.win_id==APP_TRACKER;
    if ((!list && win.win_id!=APP_TASKS) || cap!=LIMIT || reply>LIMIT) return -1;
    struct message m={.op=reply};
    if (reply!=-2) {
        size_t n=reply>0?(list?LIMIT:reply):0;
        memcpy(m.data,data,n);
        n+=sizeof m.op;
        if (TEMP_FAILURE_RETRY(send(3,&m,n,MSG_NOSIGNAL))!=(ssize_t)n) return -1;
    }
    ssize_t size=TEMP_FAILURE_RETRY(recv(3,&m,sizeof m,MSG_TRUNC));
    memset(data,0,cap);
    if (list) {
        struct listing q;
        if (size!=sizeof m.op+sizeof q || m.op!=LIST) return -1;
        memcpy(&q,m.data,sizeof q);
        if (q.path[15] || q.filter[128] || q.page>65535) return -1;
        memcpy(data,&q,sizeof q);
    } else {
        if (size!=sizeof m.op+7 || m.op!=FETCH || memcmp(m.data,"refresh",7)) return -1;
        uint64_t now=display_time();
        memcpy(data+16,&now,sizeof now);
    }
    return 0;
}

// A complete reply, including all image chunks, shares one deadline.
static ssize_t response(void *data,size_t cap,int64_t end) {
    struct pollfd f={service,POLLIN,0};
    while (wait_before(&f,end)==1) {
        ssize_t n=recv(service,data,cap,MSG_TRUNC|MSG_DONTWAIT);
        if (n<0 && (errno==EINTR || errno==EAGAIN)) continue;
        int64_t now=deadline_ms();
        if (now>=0 && now<end) return n;
        break;
    }
    return -1;
}

static int request(int op,const void *input,size_t n,void *out,size_t cap) {
    if (service<0 || n>LIMIT || cap!=LIMIT || !out) return -1;
    struct message m={.op=op};
    if (n) memcpy(m.data,input,n);
    size_t size=sizeof op+n;
    if (TEMP_FAILURE_RETRY(send(service,&m,size,MSG_NOSIGNAL|MSG_DONTWAIT))!=(ssize_t)size) {
        close(service); service=-1; return -1;
    }
    int64_t now=deadline_ms();
    ssize_t got=now<0?-1:response(&m,sizeof m,now+4000);
    int bytes=m.op>0?(op==LIST?LIMIT:m.op):0;
    if (m.op>LIMIT || got!=(ssize_t)sizeof op+bytes) {
        close(service); service=-1; return -1;
    }
    if (bytes) memcpy(out,m.data,bytes);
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

int rbd_frame(void *bytes,size_t n) {
    int op=IMAGE,pos;
    if (service<0 || !bytes || n!=RGB_BYTES) return -1;
    if (TEMP_FAILURE_RETRY(send(service,&op,sizeof op,MSG_NOSIGNAL|MSG_DONTWAIT))!=sizeof op) goto lost;
    int64_t now=deadline_ms();
    if (now<0 || response(&pos,sizeof pos,now+4000)!=sizeof pos) goto lost;
    if (pos<0) return -1;
    for (size_t off=0;off<n;off+=FRAME_CHUNK)
        if (response((unsigned char *)bytes+off,FRAME_CHUNK,now+4000)!=FRAME_CHUNK) goto lost;
    return pos;
lost:
    close(service); service=-1;
    return -1;
}

int rbd_fetch(const char *cmd,size_t n,void *out,size_t cap) {
    int r=request(FETCH,cmd,n,out,cap);
    if (win.win_id==APP_ACTIVITY && r>0) {
        if (n==5 && !memcmp(cmd,"pause",5)) { paused=1; refresh_due=0; }
        if (n==6 && !memcmp(cmd,"resume",6)) { paused=0; refresh_due=0; }
    }
    if ((win.win_id==APP_PREFS || win.win_id==APP_KEYMAP) && (r==1 || r==2)) preference=*(unsigned char *)out&1;
    return r;
}
