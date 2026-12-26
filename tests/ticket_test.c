// Build against the desktop's normal libdrm headers, with --gc-sections.
// No device, display or running renderer is needed.
#include "../platform/hdmi.c"
#include <assert.h>

int main(void) {
    uint8_t pixel=0;
    struct client *c=clients+1;
    c->front=&pixel;
    c->panel.count=1;
    c->panel.grant=19;
    c->panel.win.epoch=2;
    assert(rbd_ticket(1,NULL,0) && observed==1 && expires>millis());
    assert(!rbd_ticket(2,NULL,0) && !observed && !expires);
    assert(rbd_ticket(1,NULL,0));
    c->panel.staged=1;
    assert(!rbd_ticket(1,NULL,0) && !observed && !expires);
    c->panel.staged=0;
    assert(rbd_ticket(1,NULL,0));
    char tag[80];
    size_t n=snprintf(tag,sizeof tag,"19.2.%llu",(unsigned long long)observation);
    request=observed;
    observed=0;
    assert(rbd_ticket(1,(uint8_t *)tag,n));
    assert(!rbd_ticket(1,(uint8_t *)tag,n));
    puts("Ticket invalidation and single-use verification OK");
}
