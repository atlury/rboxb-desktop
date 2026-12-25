// Fixed sources for both the tray and the isolated Activity service.
struct metrics { uint64_t stamp, temp, link, total, idle, rx, tx, memory; };
_Static_assert(sizeof(struct metrics)==64,"Blood reads eight little-endian words");
struct counters { int fd[6]; };
enum { TOTAL, AVAILABLE, EMPTY, CACHED, BUFFERS, RECLAIM, ANON, SHARED, SLAB, SWAP, UNUSED, FIELDS };
static void counters_open(struct counters *f,int full) {
    static const char *const paths[]={
        "/sys/class/thermal/thermal_zone0/temp","/sys/class/net/usb0/carrier",
        "/sys/class/net/usb0/statistics/rx_bytes","/sys/class/net/usb0/statistics/tx_bytes",
        "/proc/stat","/proc/meminfo"
    };
    for (int i=0;i<6;i++) f->fd[i]=full || i<2?open(paths[i],O_RDONLY|O_CLOEXEC|O_NONBLOCK):-1;
}

static uint64_t number(int fd) {
    char b[32],*end;
    ssize_t n=fd<0?-1:TEMP_FAILURE_RETRY(pread(fd,b,sizeof b-1,0));
    if (n<2 || b[n-1]!='\n' || *b<'0' || *b>'9') return UINT64_MAX;
    b[n-1]=0;
    errno=0;
    uint64_t value=strtoull(b,&end,10);
    return errno || *end?UINT64_MAX:value;
}

static void ram_fields(char *buf,uint64_t *ram) {
    static const char *const keys[FIELDS]={"MemTotal","MemAvailable","MemFree","Cached","Buffers",
        "SReclaimable","AnonPages","Shmem","SUnreclaim","SwapTotal","SwapFree"};
    for (int i=0;i<FIELDS;i++) ram[i]=UINT64_MAX;
    char *line;
    while ((line=strsep(&buf,"\n"))) {
        char *end=strchr(line,':');
        if (!end) continue;
        *end++=0;
        for (int i=0;i<FIELDS;i++) if (!strcmp(keys[i],line)) {
            unsigned long long kb;
            int n=0;
            if (sscanf(end,"%llu kB%n",&kb,&n)==1 && n && !end[n] && kb<UINT64_MAX/100) ram[i]=kb;
            break;
        }
    }
}

static void measure(struct metrics *m,const struct counters *f,uint64_t *ram) {
    struct timespec now;
    *m=(struct metrics){.memory=UINT64_MAX,.temp=number(f->fd[0]),.link=number(f->fd[1])};
    if (!clock_gettime(CLOCK_MONOTONIC,&now)) m->stamp=(uint64_t)now.tv_sec*1000+now.tv_nsec/1000000;
    m->rx=number(f->fd[2]);
    m->tx=number(f->fd[3]);
    char buf[4096];
    ssize_t n=f->fd[4]<0?-1:TEMP_FAILURE_RETRY(pread(f->fd[4],buf,sizeof buf-1,0));
    if (n>0) {
        buf[n]=0;
        unsigned long long a,b,c,d,e,g,h,j;
        if (sscanf(buf,"cpu %llu %llu %llu %llu %llu %llu %llu %llu",&a,&b,&c,&d,&e,&g,&h,&j)==8) {
            m->total=a+b+c+d+e+g+h+j;
            m->idle=d+e;
        }
    }
    if (!ram && f->fd[5]<0) return;
    uint64_t tmp[FIELDS];
    if (!ram) ram=tmp;
    n=f->fd[5]<0?-1:TEMP_FAILURE_RETRY(pread(f->fd[5],buf,sizeof buf-1,0));
    buf[n>0?n:0]=0;
    ram_fields(buf,ram);
    if (ram[TOTAL] && ram[TOTAL]!=UINT64_MAX && ram[AVAILABLE]<=ram[TOTAL])
        m->memory=(ram[TOTAL]-ram[AVAILABLE])*100/ram[TOTAL];
}
