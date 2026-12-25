// Deliver actual pointer hits to both direct clients through the desktop transport.
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int rbd_start(int);
int rbd_launch(unsigned,unsigned,unsigned);
int rbd_next(uint8_t *,size_t);
int rbd_hit(unsigned,int,int);
int rbd_copy(unsigned,uint8_t *,size_t,int,int);
int rbd_stop(unsigned);

int main(void) {
    alarm(15);
    int stream[2];
    assert(!pipe(stream) && dup2(stream[0],0)==0);
    assert(!setenv("RBD_TEST_TOOLKITS","1",1));
    assert(rbd_start(2)>0);
    static uint8_t current[1280*800*4], before[sizeof current], input[96];
    for (int id=28;id<=29;id++) assert(!rbd_launch(id,320,400));
    int frames[30]={0};
    while (frames[28]<2 || frames[29]<2) {
        int id=rbd_next(input,sizeof input)-100;
        assert(id==28 || id==29);
        int x=(id-28)*320;
        assert(rbd_copy(id,current,sizeof current,x,0)==1);
        if (!frames[id]++) {
            assert(rbd_copy(id,before,sizeof before,x,0)==1);
            assert(!rbd_hit(id,x+321,170));
            assert(rbd_hit(id,x+120,180)==1);
        } else {
            int changed=0;
            for (int y=0;y<400;y++) {
                size_t i=(y*1280+x)*4;
                changed|=memcmp(current+i,before+i,320*4);
            }
            assert(changed);
        }
    }
    assert(!rbd_stop(28) && !rbd_stop(29));
}
