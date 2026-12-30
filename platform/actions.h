// Optional, private socket to a separate user process. No tool or device
// descriptors reach the renderer. Virtual sessions never receive this channel.
#include "netlink.h"
static int actions=-1,watch=-1,usb_view;
static int64_t pending_until;
static int64_t deadline_ms(void);

static int owned(int fd,int dir) {
    struct stat s;
    return fd>=0 && !fstat(fd,&s) && !s.st_uid && !(s.st_mode&06022) &&
        (dir?S_ISDIR(s.st_mode):S_ISREG(s.st_mode) && s.st_nlink==1 && (s.st_mode&0111));
}

static int sibling_dir(void) {
    char path[4096];
    ssize_t n=readlink("/proc/self/exe",path,sizeof path);
    if (n<=0 || n>=(ssize_t)sizeof path) return -1;
    path[n]=0;
    char *slash=strrchr(path,'/');
    if (!slash) return -1;
    *slash=0;
    int d=open(path,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if (owned(d,1)) return d;
    if (d>=0) close(d);
    return -1;
}

// This is called only by the local Media broker before it creates threads.
static int audio_worker(void) {
    int d=sibling_dir(),p[2];
    if (d<0 || !geteuid()) { if (d>=0) close(d); return -1; }
    int app=openat(d,"rbd-audio",O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
    close(d);
    if (!owned(app,0) || socketpair(AF_UNIX,SOCK_CLOEXEC|SOCK_SEQPACKET,0,p)) {
        if (app>=0) close(app);
        return -1;
    }
    pid_t owner=getpid(),pid=fork();
    if (!pid) {
        if (prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=owner ||
            dup2(p[1],3)!=3 || dup2(app,5)!=5 || fcntl(5,F_SETFD,FD_CLOEXEC) ||
            syscall(SYS_close_range,6u,~0u,0u) || pin_execution(5,1) || restrict_panel(2)) _exit(126);
        close(4);
        fexecve(5,(char *[]){"rbd-audio","local",NULL},
                (char *[]){"LC_ALL=C","HOME=/nonexistent",NULL});
        _exit(126);
    }
    close(app);close(p[1]);
    struct timeval timeout={1,0};
    if (pid<0 || setsockopt(p[0],SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout) ||
        setsockopt(p[0],SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof timeout)) {
        close(p[0]);return -1;
    }
    return p[0];
}

static void start_actions(void) {
    const char *role=win.win_id==APP_PREFS?"devices":win.win_id==APP_DRIVE?"drives":
                     win.win_id==APP_UPDATES?"updates":win.win_id==APP_EXPANDER?"archives":NULL;
    const char *allow=getenv("RBD_SERVICES");
    if (!role || !allow || strcmp(allow,"1") || (appearance&2) || !geteuid()) return;
    int mode=O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK;
    int workdir=open(role,mode|O_DIRECTORY),d=-1,app=-1,tools_fd=-1,tool[4]={-1,-1,-1,-1},p[2];
    struct stat st;
    if (workdir<0 || fstat(workdir,&st) || st.st_uid!=geteuid() || (st.st_mode&07777)!=0700) goto out;
    d=sibling_dir();
    if (!owned(d,1) || !owned(app=openat(d,"rbd-services",mode),0)) goto out;
    const char *names[4]={"tar","zip","unzip","rb-seal"};
    const char *files=getenv("RBD_FILE_KEYS");
    int count=win.win_id==APP_EXPANDER?3:win.win_id==APP_DRIVE?0:1;
    if (count==3 && files && !strcmp(files,"1")) count++;
    if (count==1) names[0]=win.win_id==APP_UPDATES?"zpk":"ntpdig";
    if (count) {
        tools_fd=openat(d,"rboxb",mode|O_DIRECTORY);
        if (!owned(tools_fd,1)) {
            if (win.win_id!=APP_PREFS) goto out;
            count=0;
        }
        for (int i=0;i<count;i++) {
            int fd=openat(tools_fd,names[i],mode);
            if (owned(fd,0)) tool[i]=fcntl(fd,F_DUPFD_CLOEXEC,8);
            if (fd>=0) close(fd);
            if (tool[i]<0 && win.win_id!=APP_PREFS) goto out;
        }
    }
    if (socketpair(AF_UNIX,SOCK_CLOEXEC|SOCK_SEQPACKET,0,p)) goto out;
    pid_t pid=fork();
    if (!pid) {
        struct rlimit memory={512UL<<20,512UL<<20},files={64,64};
        int exe=fcntl(app,F_DUPFD_CLOEXEC,8);
        umask(077);
        if (exe<0 || setrlimit(RLIMIT_AS,&memory) || setrlimit(RLIMIT_NOFILE,&files) ||
            prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0) || fchdir(workdir) ||
            syscall(SYS_close_range,3u,~0u,CLOSE_RANGE_CLOEXEC) || dup2(p[1],3)!=3 ||
            signal(SIGCHLD,SIG_DFL)==SIG_ERR) _exit(126);
        if (p[1]==3 && fcntl(3,F_SETFD,0)) _exit(126);
        for (int i=0;i<count;i++)
            if (tool[i]>=0 && dup2(tool[i],4+i)!=4+i) _exit(126);
        // Finish an already accepted transaction even if the window goes away.
        // EOF then retires the worker, including on resize or session exit.
        fexecve(exe,(char *[]){"rbd-services",(char *)role,NULL},
                (char *[]){"LC_ALL=C","HOME=/nonexistent","PATH=/usr/bin:/bin",NULL});
        _exit(126);
    }
    close(p[1]);
    if (pid<0) { close(p[0]); goto out; }
    actions=p[0];
    if (win.win_id==APP_PREFS) {
        watch=socket(AF_NETLINK,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,NETLINK_KOBJECT_UEVENT);
        struct sockaddr_nl a={.nl_family=AF_NETLINK,.nl_groups=1};
        if (watch>=0 && bind(watch,(struct sockaddr *)&a,sizeof a)) { close(watch);watch=-1; }
    }
out:
    if (workdir>=0) close(workdir);
    if (d>=0) close(d);
    if (app>=0) close(app);
    if (tools_fd>=0) close(tools_fd);
    for (int i=0;i<4;i++) if (tool[i]>=0) close(tool[i]);
}

// Drain past unrelated uevents. A dropped packet, broken monitor or an
// unbounded backlog invalidates the displayed selection as well.
static int usb_changed(void) {
    static const char usb[]="\0SUBSYSTEM=usb";
    int changed=0;
    for (int i=0;i<64;i++) {
        char ev[4096];
        ssize_t n=kernel_datagram(watch,ev,sizeof ev);
        if (n>=0) {
            if (memmem(ev,n,usb,sizeof usb)) changed=1;
        } else if (errno==EAGAIN) return changed;
        else if (errno==ENOBUFS) changed=1;
        else if (errno!=EINTR) { close(watch);watch=-1;return 1; }
    }
    return 1;
}

int rbd_operation(const char *cmd,size_t n,uint8_t *data,size_t cap) {
    if (actions<0 || cap!=LIMIT || n>160) return -1;
    if (n==1 && *cmd=='?') return 0;
    if (n==1 && *cmd=='+') {
        const char *value=getenv("RBD_FILE_KEYS");
        return win.win_id==APP_EXPANDER && value && !strcmp(value,"1")?0:-1;
    }
    if (n==1 && *cmd=='-') { usb_view=0; return 0; }
    if (n) {
        int64_t now=deadline_ms();
        if (pending_until || now<0) return -1;
        int device=n>6 && (!memcmp(cmd,"allow ",6) || !memcmp(cmd,"block ",6));
        // Recheck after input dispatch. The worker also compares the entire
        // current USBGuard inventory with the one returned to this client.
        if (device && (!usb_view || watch<0 || usb_changed())) { usb_view=0;return -1; }
        if (TEMP_FAILURE_RETRY(send(actions,cmd,n,MSG_DONTWAIT|MSG_NOSIGNAL))!=(ssize_t)n) {
            close(actions); actions=-1; usb_view=0; return -1;
        }
        pending_until=now+100000;
        usb_view=(n==3 && !memcmp(cmd,"usb",3)) || device;
        return 0;
    }
    if (!pending_until) return -1;
    int64_t end=pending_until;
    pending_until=0;
    ssize_t r=TEMP_FAILURE_RETRY(recv(actions,data,cap,MSG_TRUNC|MSG_DONTWAIT));
    int64_t now=deadline_ms();
    if (r>0 && r<=(ssize_t)cap && now>=0 && now<end) return (int)r;
    close(actions);actions=-1;usb_view=0;
    return -1;
}

static int operation_event(void) {
    struct pollfd f[3]={{3,POLLIN,0},{pending_until?actions:-1,POLLIN,0},{!pending_until && usb_view?watch:-1,POLLIN,0}};
    int64_t left=pending_until?pending_until-deadline_ms():-1;
    if (pending_until && (left<=0 || left>100000)) return 1;
    int n=poll(f,3,(int)left);
    if (n<0) return errno==EINTR?0:-1;
    if (!n || f[1].revents) return 1;
    if (f[2].revents && usb_changed()) return 2;
    if (f[0].revents) return 3;
    return 0;
}
