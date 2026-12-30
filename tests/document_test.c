// Inject a failed publication after the new file is synced and before the rename.
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/socket.h>
#include <linux/netlink.h>
#include <stdio.h>
#include <string.h>
static int fail;
static int replace(int d,const char *src,int dir,const char *dst,unsigned flags) {
    if (fail==1) { errno=EIO; return -1; }
    return syscall(SYS_renameat2,d,src,dir,dst,flags);
}
static int directory_fd;
static int sync_file(int fd) {
    if ((fail==2 && fd==directory_fd) || (fail==3 && (fcntl(fd,F_GETFL)&O_DIRECTORY))) { errno=EIO; return -1; }
    return fsync(fd);
}
static int interrupt_write,interrupt_read;
static ssize_t partial_write(int fd,const void *data,size_t n) {
    if (interrupt_write) { interrupt_write=0; errno=EINTR; return -1; }
    return write(fd,data,n>127?127:n);
}
static ssize_t partial_read(int fd,void *data,size_t n) {
    if (interrupt_read) { interrupt_read=0; errno=EINTR; return -1; }
    return read(fd,data,n>507?507:n);
}
// Local packet sockets provide deterministic netlink payloads and origins.
static int fake_watch=-1;
static ssize_t from_watch(int fd,void *p,size_t cap,int flags,struct sockaddr *src,socklen_t *len) {
    if (fd!=fake_watch) return recvfrom(fd,p,cap,flags,src,len);
    assert(*len==sizeof(struct sockaddr_nl));
    ssize_t n=recv(fd,p,cap,flags);
    if (n>0) {
        struct sockaddr_nl nl={.nl_family=AF_NETLINK,.nl_pid=*(char *)p=='x'?12:0};
        memcpy(src,&nl,sizeof nl);
    }
    return n;
}
#define recvfrom(...) from_watch(__VA_ARGS__)
#define read(...) partial_read(__VA_ARGS__)
#define write(...) partial_write(__VA_ARGS__)
#define fsync sync_file
#define renameat2 replace
#include "../platform/panel.c"
static void hotplug(void) {
    int input[2],events[2],worker[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,input) && dup2(input[0],3)==3);
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,events));
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,worker));
    fake_watch=watch=events[0];actions=worker[0];usb_view=1;
    static const char usb[]="a\0SUBSYSTEM=usb";
    unsigned char data[LIMIT];
    assert(send(input[1],"confirm",7,0)==7);
    assert(send(events[1],"x\0SUBSYSTEM=usb",sizeof usb,0)==sizeof usb);
    assert(operation_event()==3);
    assert(send(events[1],"a\0SUBSYSTEM=net",sizeof usb,0)==sizeof usb);
    assert(send(events[1],usb,sizeof usb,0)==sizeof usb);
    assert(rbd_wait(data,sizeof data)==6 && !memcmp(data,"hotusb",6));
    assert(operation_event()==3);
    assert(send(events[1],usb,sizeof usb,0)==sizeof usb);
    assert(rbd_operation("allow 1",7,data,LIMIT)<0);
    assert(recv(worker[1],data,LIMIT,MSG_DONTWAIT)<0 && errno==EAGAIN);
}
int main(void) {
    pid_t child=fork();
    assert(child>=0);
    if (!child) { hotplug();_exit(0); }
    int reaped;
    assert(waitpid(child,&reaped,0)==child && WIFEXITED(reaped) && !WEXITSTATUS(reaped));
    char root[]="/tmp/rbd-doc-XXXXXX";
    assert(mkdtemp(root) && !chdir(root) && !mkdir("notes",0700));
    // Exercise each role with well-formed requests for another service.
    for (unsigned id=1;id<APP_END;id++) {
        win.win_id=id;
        struct message m={.op=LOAD};
        if (id!=APP_EDIT && id!=APP_NOTES && id!=APP_PEOPLE) {
            assert(serve(&m,0)==-1);
            m.op=SAVE;
            assert(serve(&m,0)==-1);
            m.op=RECOVER;
            assert(serve(&m,0)==-1);
        }
        struct listing q={.path="/usr"};
        m.op=LIST;
        memcpy(m.data,&q,sizeof q);
        if (id!=APP_TRACKER) assert(serve(&m,sizeof q)==-1);
        m.op=IMAGE;
        assert(serve(&m,0)==-1); // images have a dedicated framing path
        m.op=RUN;
        memcpy(m.data,"uname",5);
        if (id!=APP_TERM) assert(serve(&m,5)==-1);
        m.op=7; // Former raw extraction request is always refused.
        assert(serve(&m,1)==-1);
    }
    unsigned char data[LIMIT+1]={0};
    // Late transactions and incorrectly framed replies retire the channel.
    int service_pair[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,service_pair));
    actions=service_pair[0];
    assert(!rbd_operation("usb",3,data,LIMIT));
    assert(send(service_pair[1],"late",4,0)==4);
    pending_until=deadline_ms();
    assert(operation_event()==1 && rbd_operation("",0,data,LIMIT)<0 && actions<0);
    close(service_pair[1]);
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,service_pair));
    service=service_pair[0];
    int reply[2]={-1,0};
    assert(send(service_pair[1],reply,sizeof reply,0)==sizeof reply);
    assert(response(data,LIMIT,deadline_ms())<0);
    assert(request(FETCH,"refresh",7,data,LIMIT)<0 && service<0);
    close(service_pair[1]);
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,service_pair));
    service=service_pair[0];
    close(service_pair[1]);
    assert(request(FETCH,"refresh",7,data,LIMIT)<0 && service<0);
    int d=notes_dir();
    assert(d>=0);
    directory_fd=d;
    // The service may read a no-follow document but only use its designated file operations.
    pid_t check=fork();
    assert(check>=0);
    if (!check) {
        win.win_id=APP_DIFF;
        assert(!restrict_panel(1));
        int dir=notes_dir();
        assert(dir>=0 && !close(dir));
        assert(openat(d,".",O_DIRECTORY|O_RDONLY)<0 && errno==EPERM);
        assert(unlinkat(d,"missing",AT_REMOVEDIR)<0 && errno==EPERM);
        assert(renameat2(d,"missing",d,"missing2",RENAME_EXCHANGE)<0 && errno==EPERM);
        assert(fcntl(d,F_DUPFD,0)<0 && errno==EPERM);
        assert(mmap(NULL,4096,PROT_READ|PROT_EXEC,MAP_PRIVATE|MAP_ANONYMOUS,-1,0)==MAP_FAILED && errno==EPERM);
        _exit(0);
    }
    int status;
    assert(waitpid(check,&status,0)==check && WIFEXITED(status) && !WEXITSTATUS(status));
    for (int role=0;role<3;role++) {
        check=fork();
        assert(check>=0);
        if (!check) {
            win.win_id=role==2?APP_TERM:APP_CLOCK;
            if (role==2) assert(dup2(d,5)==5);
            assert(!restrict_panel(role==2?3:role));
            if (role==2) {
                assert(mmap(NULL,4096,PROT_READ|PROT_EXEC,MAP_PRIVATE|MAP_ANONYMOUS,-1,0)==MAP_FAILED && errno==EPERM);
                void *page=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
                assert(page!=MAP_FAILED);
                assert(mprotect(page,4096,PROT_READ|PROT_EXEC)<0 && errno==EPERM);
                assert(!munmap(page,4096));
                assert(close(5)<0 && errno==EPERM);
                assert(dup3(d,5,O_CLOEXEC)<0 && errno==EPERM);
                assert(ioctl(d,TIOCSTI,"x")<0 && errno==EPERM);
            } else {
                struct stat st;
                assert(!syscall(SYS_fstat,d,&st));
                assert(syscall(SYS_newfstatat,d,".",&st,AT_EMPTY_PATH)<0 && errno==EPERM);
            }
            _exit(0);
        }
        assert(waitpid(check,&status,0)==check && WIFEXITED(status) && !WEXITSTATUS(status));
    }
    // The real directory ordering test is in observations.blood.
    int pair[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair));
    check=fork();
    assert(check>=0);
    if (!check) {
        close(pair[0]);
        assert(dup2(pair[1],3)==3);
        win.win_id=APP_TRACKER;
        assert(!restrict_panel(1));
        assert(!rbd_observe(-2,data,LIMIT) && !strcmp((char *)data,"/usr/bin"));
        assert(rbd_observe(0,data,LIMIT)<0);
        _exit(0);
    }
    close(pair[1]);
    struct { int op; struct listing q; } view={LIST,{.path="/usr/bin"}};
    assert(send(pair[0],&view,sizeof view,0)==sizeof view);
    view.q.page=65536;
    assert(send(pair[0],&view,sizeof view,0)==sizeof view);
    int result;
    assert(recv(pair[0],&result,sizeof result,0)==sizeof result && result==0);
    close(pair[0]);
    assert(waitpid(check,&status,0)==check && WIFEXITED(status) && !WEXITSTATUS(status));
    char old[48];
    snprintf(old,sizeof old,".save-%ld",(long)getpid());
    assert(!publish(d,old,"x",1,1));
    interrupt_write=interrupt_read=1;
    assert(!publish(d,"edge",data,LIMIT,1) && private_read(d,"edge",data,LIMIT)==LIMIT);
    assert(!publish(d,"edge",data,LIMIT+1,0) && private_read(d,"edge",data,LIMIT)<0);
    fail=2;
    assert(publish(d,"edge","Y",1,0)==-2 && private_read(d,"edge",data,LIMIT)==1 && data[0]=='Y');
    fail=0;
    assert(!unlinkat(d,"edge",0) && !unlinkat(d,old,0));
    win.win_id=APP_PREFS;
    struct message m={.op=FETCH};
    memcpy(m.data,"toggle",6);
    assert(serve(&m,6)==1 && m.data[0]==1 && saved_setting(APP_PREFS));
    fail=3;
    memcpy(m.data,"toggle",6);
    assert(serve(&m,6)==2 && m.data[0]==0 && m.data[1]==1 && !saved_setting(APP_PREFS));
    fail=0;
    assert(!unlinkat(d,"Wallpaper",0));
    assert(fetch(APP_PREFS,"input 1",data)<0 && fetch(APP_KEYMAP,"input 4",data)<0);
    for (int i=0;i<4;i++) {
        char cmd[]="input 0";
        cmd[6]+=i;
        assert(fetch(APP_KEYMAP,cmd,data)==1 && saved_setting(APP_KEYMAP)==(4<<i)-2);
    }
    assert(fetch(APP_KEYMAP,"toggle",data)==1 && data[0]==31 && saved_setting(APP_KEYMAP)==31);
    assert(!unlinkat(d,"Layout",0));
    assert(media_adjust("audio",data)==2 && data[0]==10 && !data[1]);
    for (int i=0;i<12;i++) assert(media_adjust("softer",data)==2);
    assert(!data[0]);
    for (int i=0;i<12;i++) assert(media_adjust("louder",data)==2);
    assert(data[0]==10 && media_adjust("other",data)<0);
    for (int i=1;i<=3;i++) assert(media_adjust("output",data)==2 && data[1]==i%3);
    win.win_id=APP_NOTES;
    m.op=RECOVER;
    m.data[0]=0;
    assert(serve(&m,1)<0);
    m.data[0]='A';
    assert(!flock(d,LOCK_EX) && serve(&m,1)<0 && !flock(d,LOCK_UN));
    assert(!serve(&m,1) && serve(&m,1)<0 && !unlinkat(d,"Recovered-Notes.txt",0));
    win.win_id=APP_EXPANDER;
    m.op=7; // Former raw extraction request is always refused.
    assert(serve(&m,1)<0 && serve(&m,LIMIT+1)<0);
    assert(!publish(d,"Clip.wav","x",1,1));
    static unsigned char frame[RGB_BYTES];
    assert(!publish(d,"Clip.rgb",frame,sizeof frame,1));
    for (int i=0;i<40;i++) assert(media_start(d,-1)<0 && media_read(frame)<0);
    assert(!unlinkat(d,"Clip.wav",0) && !unlinkat(d,"Clip.rgb",0));
    assert(!publish(d,"Note.txt","x",1,1));
    assert(document("Note.txt",0,data,0)==1);
    assert(!publish(d,"Note.txt","y",1,0) && document("Note.txt",1,data,1)==-5);
    assert(!unlinkat(d,"Note.txt",0));
    close(d);
    assert(document("Note.txt",0,data,0)==0);
    data[0]='A';
    assert(!document("Note.txt",1,data,1));
    fail=1;
    data[0]='B';
    assert(document("Note.txt",1,data,1)==-1);
    assert(document("Note.txt",0,data,0)==1 && data[0]=='A');
    assert(!unlink("notes/Note.txt") && !symlink("missing","notes/Note.txt"));
    assert(document("Note.txt",1,data,1)<0);
    assert(!unlink("notes/Note.txt") && !rmdir("notes") && !chdir("/") && !rmdir(root));
}
