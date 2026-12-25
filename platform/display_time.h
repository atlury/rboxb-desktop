#pragma once
#include <stdlib.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>

// Boot-relative UTC is an estimate only when the supplied baseline was used.
static inline int64_t display_seconds(unsigned char *estimated) {
    const char *base=getenv("RBD_TIME_BASE");
    struct timespec elapsed;
    if (estimated) *estimated=0;
    if (!base || clock_gettime(CLOCK_BOOTTIME,&elapsed)) return time(NULL);
    char *end;
    errno=0;
    long long anchor=strtoll(base,&end,10);
    if (errno || *end || anchor<=0 || anchor>4102444800LL) return time(NULL);
    if (estimated) *estimated=1;
    return anchor+(int64_t)elapsed.tv_sec;
}
static inline int64_t display_time(void) { return display_seconds(NULL); }
