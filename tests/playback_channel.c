// No audio hardware or media files required. Exercise the broker loop.
#include "../platform/playback.c"
#include <assert.h>
#include <pthread.h>
#include <poll.h>
#include <sys/eventfd.h>

struct worker { int work, event, channel; };
static void *run(void *arg) {
    struct worker *w=arg;
    media_loop(w->work,w->event,w->channel);
    return NULL;
}
static void request(struct worker *w) {
    atomic_store(&running,1);
    assert(!eventfd_write(w->work,1));
}
static void failed(struct worker *w) {
    uint64_t n;
    assert(!eventfd_read(w->event,&n) && n==1 && atomic_load(&position)==-1);
    while (atomic_load(&running)) sched_yield();
}
int main(void) {
    alarm(6);
    int pair[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair));
    struct timeval t={1,0};
    assert(!setsockopt(pair[0],SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t));
    struct worker w={eventfd(0,0),eventfd(0,0),pair[0]};
    assert(w.work>=0 && w.event>=0);
    pthread_t thread;
    assert(!pthread_create(&thread,NULL,run,&w));

    unsigned char sink;
    uint32_t ack=UINT32_MAX;
    request(&w);
    assert(recv(pair[1],&sink,1,0)==1 && sink==4);
    assert(send(pair[1],&ack,sizeof ack,0)==sizeof ack);
    failed(&w); // Explicit device refusal permits a new route.
    request(&w);
    assert(recv(pair[1],&sink,1,0)==1 && sink==4);
    failed(&w); // No acknowledgement before the receive deadline.
    ack=0;
    assert(send(pair[1],&ack,sizeof ack,MSG_NOSIGNAL)<0 && errno==EPIPE);
    request(&w);
    failed(&w);
    assert(recv(pair[1],&sink,1,0)==0);
    assert(!eventfd_write(w.work,1) && !pthread_join(thread,NULL));
    close(pair[1]);close(w.work);close(w.event);
}
