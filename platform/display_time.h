#ifndef RBD_DISPLAY_TIME_H
#define RBD_DISPLAY_TIME_H
#include <stdlib.h>
#include <time.h>

// An optional boot-relative UTC estimate only affects display widgets.
static inline time_t display_time(void) {
    const char *base=getenv("RBD_TIME_BASE");
    struct timespec elapsed;
    if (!base || clock_gettime(CLOCK_BOOTTIME,&elapsed)) return time(NULL);
    char *end;
    long anchor=strtol(base,&end,10);
    if (*end || anchor<=0 || anchor>4102444800L) return time(NULL);
    return anchor+elapsed.tv_sec;
}

#endif
