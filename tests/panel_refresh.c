#include <assert.h>
#include <unistd.h>
#include "../platform/panel_refresh.h"

static int64_t now;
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
        assert(panel_wait_input(fds[0],period,&due,sample)==0 && due==0);
        now+=5*period;
        assert(panel_wait_input(fds[0],period,&due,sample)==1);
        assert(due==now+period);
        now=-1;
        assert(panel_wait_input(fds[0],period,&due,sample)==-1);
    }
    close(fds[0]);
    close(fds[1]);
}
