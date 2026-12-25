// One outstanding request. The display thread never waits for sysfs or procfs.
#ifndef RBD_METRICS_H
#define RBD_METRICS_H
struct metrics { uint64_t stamp, temp, link, total, idle, rx, tx, memory; };
_Static_assert(sizeof(struct metrics)==64,"Blood reads eight little-endian words");
struct sample { uint64_t generation; struct metrics data; };
static int sensor[2]={-1,-1};
// Bit zero selects graph counters. Changing visibility or sample rate
// invalidates the result of a read that may still be in progress.
static uint64_t generation;
static int busy;
static int64_t sample_due;

static uint64_t number(const char *path) {
    char b[32],*end;
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NONBLOCK);
    if (fd<0) return UINT64_MAX;
    ssize_t n=read(fd,b,sizeof b-1);
    close(fd);
    if (n<2 || b[n-1]!='\n' || *b<'0' || *b>'9') return UINT64_MAX;
    b[n-1]=0;
    errno=0;
    uint64_t value=strtoull(b,&end,10);
    return errno || *end?UINT64_MAX:value;
}

static void measure(struct metrics *m,int graphs) {
    *m=(struct metrics){.stamp=millis(),.memory=UINT64_MAX};
    m->temp=number("/sys/class/thermal/thermal_zone0/temp");
    m->link=number("/sys/class/net/usb0/carrier");
    if (!graphs) return;
    m->rx=number("/sys/class/net/usb0/statistics/rx_bytes");
    m->tx=number("/sys/class/net/usb0/statistics/tx_bytes");
    FILE *f=fopen("/proc/stat","re");
    if (f) {
        unsigned long a,b,c,d,e,g,h,j;
        if (fscanf(f,"cpu %lu %lu %lu %lu %lu %lu %lu %lu",&a,&b,&c,&d,&e,&g,&h,&j)==8) {
            m->total=a+b+c+d+e+g+h+j;
            m->idle=d+e;
        }
        fclose(f);
    }
    f=fopen("/proc/meminfo","re");
    if (f) {
        unsigned long total,available;
        if (fscanf(f,"MemTotal: %lu kB MemFree: %*u kB MemAvailable: %lu kB",&total,&available)==2 &&
            total && available<=total) m->memory=(total-available)*100/total;
        fclose(f);
    }
}

static void *read_metrics(void *arg) {
    (void)arg;
    prctl(PR_SET_NAME,"rbd-metrics");
    struct sample s;
    while (recv(sensor[1],&s.generation,sizeof s.generation,0)==sizeof s.generation) {
        measure(&s.data,s.generation&1);
        if (send(sensor[1],&s,sizeof s,MSG_NOSIGNAL)!=sizeof s) break;
    }
    return NULL;
}

static void request_metrics(int64_t now) {
    if (sensor[0]<0) {
        pthread_t worker;
        if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,sensor)) { sample_due=0; return; }
        if (pthread_create(&worker,NULL,read_metrics,NULL)) {
            close(sensor[0]); close(sensor[1]); sensor[0]=sensor[1]=-1;
            sample_due=0; return;
        }
        pthread_detach(worker);
    }
    if (send(sensor[0],&generation,sizeof generation,MSG_DONTWAIT|MSG_NOSIGNAL)==sizeof generation) busy=1;
    sample_due=now+((generation&1)?2000:60000);
}
#endif
