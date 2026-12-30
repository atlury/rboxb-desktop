#ifdef NDEBUG
#error "Panel checks require assertions"
#endif
#include <assert.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>
#include <stdint.h>

static int64_t now;
static int interrupt_next;
static int fixture_poll(struct pollfd *p,nfds_t n,int timeout) {
    assert(timeout>0);
    if (interrupt_next) {
        interrupt_next=0;
        now++;
        errno=EINTR;
        return -1;
    }
    int rc=poll(p,n,timeout);
    if (rc==0) now+=timeout;
    return rc;
}
#define poll fixture_poll
#include "../platform/panel_refresh.h"
#undef poll

static int64_t sample(void) { return now; }

int main(void) {
    int fds[2];
    assert(pipe(fds)==0);
    // Leave one byte pending through both refresh periods.
    assert(write(fds[1],"x",1)==1);
    for (int period=1000;period<=2000;period+=1000) {
        int64_t due=0;
        for (now=0;now<period;now+=10) {
            assert(panel_wait_input(fds[0],period,&due,sample)==1);
            assert(due==period);
        }
        assert(panel_wait_input(fds[0],period,&due,sample)==0 && due==2*period);
        now+=5*period;
        assert(panel_wait_input(fds[0],period,&due,sample)==0);
        assert(panel_wait_input(fds[0],period,&due,sample)==1);
        assert(due==now+period);
        now=-1;
        assert(panel_wait_input(fds[0],period,&due,sample)==-1);
    }
    int64_t deadline=INT64_MAX;
    now=5;
    assert(panel_wait_input(fds[0],5,&deadline,sample)==1 && deadline==10);
    assert(panel_wait_input(fds[0],5,0,sample)==-1);
    assert(panel_wait_input(fds[0],5,&deadline,0)==-1);
    now=INT64_MAX;
    assert(panel_wait_input(fds[0],1,&deadline,sample)==-1);
    assert(panel_take_tick(POLLIN,POLLIN,0));
    assert(!panel_take_tick(POLLIN,POLLIN,1));
    assert(panel_take_tick(0,POLLIN,1));
    assert(!panel_take_tick(POLLHUP,POLLIN,0));
    char c;
    assert(read(fds[0],&c,1)==1);
    now=6;
    deadline=0;
    interrupt_next=1;
    assert(panel_wait_input(fds[0],2,&deadline,sample)==0);
    assert(!interrupt_next && now==8 && deadline==10);
    close(fds[1]);
    assert(panel_wait_input(fds[0],5,&deadline,sample)==1);
    close(fds[0]);
}
