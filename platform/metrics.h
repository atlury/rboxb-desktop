// One outstanding request. The display thread never waits for sysfs or procfs.
#ifndef RBD_METRICS_H
#define RBD_METRICS_H
#include "counters.h"
struct sample { uint64_t generation; struct metrics data; };
static int sensor=-1;
// Bit zero selects graph counters. Changing visibility or sample rate
// invalidates the result of a read that may still be in progress.
static uint64_t generation;
static int busy;
static int64_t sample_due;

static void *read_metrics(void *arg) {
    int fd=(intptr_t)arg;
    prctl(PR_SET_NAME,"rbd-metrics");
    struct sample s;
    while (TEMP_FAILURE_RETRY(recv(fd,&s.generation,sizeof s.generation,0))==sizeof s.generation) {
        struct counters f;
        counters_open(&f,s.generation&1);
        measure(&s.data,&f,NULL);
        for (unsigned i=0;i<6;i++) if (f.fd[i]>=0) close(f.fd[i]);
        if (TEMP_FAILURE_RETRY(send(fd,&s,sizeof s,MSG_NOSIGNAL))!=sizeof s) break;
    }
    close(fd);
    return NULL;
}

static void request_metrics(int64_t now) {
    if (sensor<0) {
        int pair[2];
        pthread_t worker;
        if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair)) { sample_due=0; return; }
        if (pthread_create(&worker,NULL,read_metrics,(void *)(intptr_t)pair[1])) {
            close(pair[0]); close(pair[1]);
            sample_due=0; return;
        }
        sensor=pair[0];
        pthread_detach(worker);
    }
    if (TEMP_FAILURE_RETRY(send(sensor,&generation,sizeof generation,MSG_DONTWAIT|MSG_NOSIGNAL))==sizeof generation) busy=1;
    else { close(sensor); sensor=-1; }
    sample_due=now+((generation&1)?2000:60000);
}
#endif
