// Exercise the real service and event loop without opening a display.
#include "../platform/hdmi.c"
#include <assert.h>

int main(void) {
    uint8_t data[LINE];
    headless=1;
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,queue));
    assert(number(-1)==UINT64_MAX);
    char input[]="MemFree: 31 kB\nMemTotal: 400 kB\nCached: 44 MB\nMemAvailable: 251 kB\n";
    uint64_t ram[FIELDS];
    ram_fields(input,ram);
    assert(ram[TOTAL]==400 && ram[EMPTY]==31 && ram[AVAILABLE]==251 && ram[CACHED]==UINT64_MAX);
    assert(rbd_minute(2)>=0);
    assert(rbd_next(data,sizeof data)==205);
    struct metrics m;
    memcpy(&m,data,sizeof m);
    assert(m.total>0 && m.total>=m.idle && m.memory<=100 && !busy);
    assert(sample_due>millis());
    // Complete a sample, fold and reopen before the loop can consume it.
    request_metrics(millis());
    struct pollfd f={sensor[0],POLLIN,0};
    assert(poll(&f,1,2000)==1);
    assert(rbd_minute(0)<0 && !sample_due && !minute_due);
    assert(rbd_minute(1)>=0);
    assert(rbd_next(data,sizeof data)==205);
    memcpy(&m,data,sizeof m);
    assert(!m.total && m.memory==UINT64_MAX && !busy);
    assert(sample_due>millis()+50000);
    // Force expiration without sleeping. Wake must preserve the first input.
    assert(rbd_minute(4)<0 && !sample_due && dim_due>millis()+590000);
    dim_due=millis()-1;
    assert(rbd_next(data,sizeof data)==206 && dimmed && !dim_due);
    assert(output_rgb(0xff8041)==0x3f2010);
    assert(send(queue[1],"tray",4,0)==4);
    assert(rbd_next(data,sizeof data)==206 && !dimmed && dim_due);
    assert(output_rgb(0xff8041)==0xff8041);
    assert(rbd_next(data,sizeof data)==4 && !memcmp(data,"tray",4));
    assert(rbd_minute(0)<0 && !dim_due);
}
