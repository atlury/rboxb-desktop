// Run optional toolkit clients with the same private socket as the reference client.
#define _GNU_SOURCE
#include "rbd_scene.h"
#include <assert.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

enum { ROW=PANEL_W*4 };
static unsigned char frame[2*ROW*PANEL_H], before[sizeof frame];
static RbdPanel panels[2];
static struct pollfd sockets[2];

static volatile sig_atomic_t release_fd;
static void interrupt_wait(int sig) {
    (void)sig;
    int saved=errno;
    uint64_t ack=(1ULL<<32)|1;
    if (write(release_fd,&ack,sizeof ack)==sizeof ack) release_fd=-1;
    errno=saved;
}

static void releases(void) {
    int f[2];
    RbdClientWin w,other;
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,f));
    // The legacy eventfd works for its owner, never as a packet release.
    assert(!rbd_win_create(&w,f[0],1,1,1));
    assert(rbd_accept(&other,f[1],1,1)<0);
    w.pending=1;
    assert(rbd_win_wait_release(&w,0)<0 && errno==ETIMEDOUT && w.pending);
    struct sigaction action={.sa_handler=interrupt_wait},old;
    sigemptyset(&action.sa_mask);
    assert(!sigaction(SIGALRM,&action,&old));
    release_fd=w.release_evfd;
    ualarm(10000,0);
    assert(!rbd_win_wait_release(&w,2000) && !w.pending && release_fd==-1);
    assert(!sigaction(SIGALRM,&old,NULL));
    rbd_win_destroy(&w);
    close(f[0]); close(f[1]);
}

static int client(void) {
    RbdClientWin w;
    assert(!rbd_accept(&w,3,PANEL_W,PANEL_H));
    int action, state=0;
    do {
        uint8_t *b=rbd_win_back_pixels(&w);
        for (unsigned i=0;i<w.size;i+=4) {
            b[i]=state?230:32; b[i+1]=60*w.win_id; b[i+2]=106; b[i+3]=255;
        }
        assert(!rbd_button(&w,"Toggle",0,0,PANEL_W,PANEL_H));
        assert(!rbd_win_commit(&w) && !rbd_win_wait_release(&w,3000));
        state=!state;
        do { action=rbd_action(&w,"Toggle"); } while (action==RBD_STALE);
    } while (action==1);
    rbd_win_destroy(&w);
    return action!=0;
}

// A tree split across packets consumes one turn per packet. Missing bodies never block another panel.
static void boundary(void) {
    int f[2];
    RbdPanel p={0};
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,f));
    p.grant=1;
    RbdNode nodes[PANEL_NODES+1]={0};
    RbdClientWin sender={.sock=f[1],.win_id=1,.epoch=1};
    assert(rbd_win_publish_tree(&sender,nodes,PANEL_NODES+1)<0);
    p.win=(RbdClientWin){.sock=f[0],.win_id=1,.epoch=1,.width=PANEL_W,.height=PANEL_H,.size=ROW*PANEL_H};
    RbdWireHdr h={RBD_PROTO_MAGIC,RBD_OP_TREE,1,1,sizeof(RbdNode)};
    assert(!rbd_send_all(f[1],&h,sizeof h));
    assert(rbd_receive(&p,frame,ROW-1,sizeof frame)<0);
    assert(rbd_receive(&p,frame,ROW,ROW*PANEL_H-1)<0);
    assert(!rbd_step(&p,frame,0) && p.awaiting);
    assert(!rbd_dispatch(&p,1,1,"Toggle"));
    assert(!rbd_send_all(f[1],&h,sizeof h) && rbd_step(&p,frame,0)<0);
    p.awaiting=0;
    h.win_id=2;
    assert(!rbd_send_all(f[1],&h,sizeof h) && rbd_step(&p,frame,0)<0);
    close(f[0]); close(f[1]);
}

static pid_t launch(int side, const char *app) {
    int f[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,f));
    pid_t pid=fork();
    assert(pid>=0);
    if (!pid) {
        assert(!prctl(PR_SET_PDEATHSIG,SIGKILL) && !prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0));
        assert(dup2(f[1],3)==3);
        execl(app,app,"--panel",NULL);
        _exit(127);
    }
    close(f[1]);
    sockets[side]=(struct pollfd){f[0],POLLIN,0};
    assert(!rbd_offer(&panels[side].win,f[0],side+1,PANEL_W,PANEL_H));
    panels[side].grant=side+10;
    return pid;
}

static void pump(unsigned left, unsigned right) {
    while (panels[0].win.epoch<left || panels[1].win.epoch<right) {
        assert(poll(sockets,2,5000)>0);
        for (int i=0;i<2;i++) if (sockets[i].revents)
            assert(rbd_step(&panels[i],frame,i)>=0);
    }
}

int main(int argc,char **argv) {
    if (argc==2 && !strcmp(argv[1],"--panel")) return client();
    assert(argc==1 || argc==3);
    boundary();
    releases();
    pid_t a=launch(0,argc==3?argv[1]:argv[0]);
    pid_t b=launch(1,argc==3?argv[2]:argv[0]);
    pump(2,2);
    if (argc==3) for (int i=0;i<2;i++) {
        assert(panels[i].count==1 && panels[i].nodes[0].role==RBD_ROLE_CHECK);
        assert(!(panels[i].nodes[0].flags&RBD_FLAG_CHECKED));
    }
    int status;
    assert(!kill(a,SIGSTOP) && waitpid(a,&status,WUNTRACED)==a && WIFSTOPPED(status));
    memcpy(before,frame,sizeof frame);
    panels[0].grant=0;
    assert(!rbd_dispatch(&panels[0],10,2,"Toggle"));
    assert(!rbd_dispatch(&panels[1],10,2,"Toggle"));
    assert(!rbd_dispatch(&panels[1],11,2,NULL));
    assert(rbd_toggle(&panels[1].win,NULL,0,0,1,1,0)<0);
    assert(rbd_action(&panels[1].win,NULL)<0);
    assert(rbd_dispatch(&panels[1],11,2,"Toggle")==1);
    pump(2,3);
    assert(!rbd_dispatch(&panels[1],11,2,"Toggle"));
    assert(memcmp(before,frame,sizeof frame));
    for (int y=0;y<PANEL_H;y++) assert(!memcmp(before+2*y*ROW,frame+2*y*ROW,ROW));
    assert(!kill(a,SIGCONT));
    panels[0].grant=12;
    assert(!rbd_dispatch(&panels[0],10,2,"Toggle"));
    assert(rbd_dispatch(&panels[0],12,2,"Toggle")==1);
    pump(3,3);
    if (argc==3) for (int i=0;i<2;i++) assert(panels[i].nodes[0].flags&RBD_FLAG_CHECKED);
    for (int y=0;y<PANEL_H;y++) memcpy(before+(2*y+1)*ROW,frame+(2*y+1)*ROW,ROW);
    assert(memcmp(before,frame,sizeof frame));
    for (int i=0;i<2;i++) {
        close(sockets[i].fd);
        assert(waitpid(i?b:a,&status,0)>0 && WIFEXITED(status) && !WEXITSTATUS(status));
        rbd_win_destroy(&panels[i].win);
    }
    fprintf(stderr,"scene two clients, stopped peer, revoked and stale actions, resume OK\n");
    return fwrite(frame,1,sizeof frame,stdout)!=sizeof frame;
}
