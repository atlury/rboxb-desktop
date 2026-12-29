#pragma once
#include <errno.h>
#include <poll.h>
#include <stdint.h>

// Input and interrupted polls share one monotonic deadline. On expiry
// coalesce missed frames so queued input gets a turn after a slow repaint.
static inline int panel_wait_input(int fd,int period,int64_t *due,int64_t (*clock_ms)(void)) {
    struct pollfd input={fd,POLLIN,0};
    for (;;) {
        int64_t now=clock_ms();
        if (now<0 || period<=0 || now>INT64_MAX-period) return -1;
        if (!*due) *due=now+period;
        if (now>=*due) {
            *due=0;
            return 0;
        }
        int n=poll(&input,1,(int)(*due-now));
        if (n>0) return n;
        if (n<0 && errno!=EINTR) return -1;
    }
}
