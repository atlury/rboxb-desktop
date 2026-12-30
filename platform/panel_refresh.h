#pragma once
#include <errno.h>
#include <poll.h>
#include <stdint.h>

// Input and interrupted polls share one monotonic deadline. On expiry
// coalesce missed frames so queued input gets a turn after a slow repaint.
static inline int panel_wait_input(int fd,int period,int64_t *due,int64_t (*clock_ms)(void)) {
    if (fd<0 || period<=0 || !due || !clock_ms) return -1;
    struct pollfd input={fd,POLLIN,0};
    for (;;) {
        int64_t now=clock_ms();
        if (now<0 || now>INT64_MAX-period) return -1;
        if (*due<=0 || *due>now+period) *due=now+period;
        if (now>=*due) {
            *due=(now-*due>=period ? now : *due)+period;
            return 0;
        }
        int n=poll(&input,1,(int)(*due-now));
        if (n>0) return n;
        if (n<0 && errno!=EINTR) return -1;
    }
}

// When both sources stay ready, each gets at least every other turn.
// Give disconnects priority over consuming the next media notification.
static inline int panel_take_tick(short input,short tick,int after_tick) {
    return (tick&POLLIN) && !(input&(POLLERR|POLLHUP|POLLNVAL)) &&
           (!(input&POLLIN) || !after_tick);
}
