// Exercise the real service and event loop without opening a display.
#define drmModeAtomicAddProperty record_property
#define rbd_keymap record_keymap
#include "../platform/hdmi.c"
#include <assert.h>

static int layout;
void record_keymap(int value) { layout=value; }
static uint64_t properties[4];
int record_property(drmModeAtomicReq *req,uint32_t obj,uint32_t key,uint64_t value) {
    assert(!req && obj==41 && key>0 && key<4);
    properties[key]=value;
    return 0;
}

static void controls(void) {
    RbdPanel *p=&clients[APP_KEYMAP].panel;
    p->count=5;
    p->nodes[0].flags=RBD_FLAG_OPTION;
    for (int i=1;i<=4;i++) {
        p->nodes[i].role=RBD_ROLE_CHECK;
        p->nodes[i].flags=RBD_FLAG_CHECKED;
    }
    assert(rbd_setting(APP_KEYMAP)==31 && layout==31);
    p->count=1; p->nodes[0].flags=RBD_FLAG_NOTICE;
    rbd_setting(APP_KEYMAP);
    assert(layout==31);
    p->count=0;
    W=2560; H=1600;
    const unsigned mib=1024*1024;
    assert(fits(W,H,0) && fits(1792,1024,14*mib));
    assert(!fits(1793,1024,14*mib) && !fits(2048,1024,14*mib));
    assert(!fits(2048,1024,17*mib));
    uint8_t pixel;
    clients[1].front=&pixel;
    clients[1].panel.win.size=16*mib;
    assert(fits(2048,1024,0) && !fits(2049,1024,0));
    clients[1]=(struct client){0};
}

int main(void) {
    uint8_t data[LINE];
    controls();
    headless=1;
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,queue));
    // A click queued before the widget changed names is stale, not malformed.
    RbdClientWin w={.sock=queue[0],.win_id=5,.epoch=4};
    struct { RbdWireHdr h; char name[32]; } click={{RBD_PROTO_MAGIC,RBD_OP_CLICK,5,3,32},"Old"};
    assert(send(queue[1],&click,sizeof click,0)==sizeof click && rbd_action(&w,"New")==RBD_STALE);
    click.h.epoch=4;
    assert(send(queue[1],&click,sizeof click,0)==sizeof click && rbd_action(&w,"New")==-1);
    // Restore an obscured rectangle before capturing the next overlapping one.
    W=5; H=3;
    uint32_t pixels[15];
    for (unsigned i=0;i<15;i++) pixels[i]=i;
    uint8_t *buf=(uint8_t *)pixels;
    assert(!rbd_under(buf,sizeof pixels,3,1,3,2,0));
    assert(rbd_under(buf,sizeof pixels,0,1,3,2,0));
    pixels[5]=pixels[11]=99;
    assert(rbd_under(buf,sizeof pixels,1,0,3,2,1));
    assert(pixels[5]==5 && pixels[11]==11);
    pixels[6]=99;
    assert(rbd_under(buf,sizeof pixels,2,1,3,2,1) && pixels[6]==6);
    assert(!rbd_under(buf,sizeof pixels,0,0,0,0,0) && !under);
    // Three draws arrive while scanout owns the other page. Preserve the middle one.
    headless=0; until=1;
    assert(!rbd_show(buf,sizeof pixels,1,1,1,1));
    assert(!rbd_show(buf,sizeof pixels,4,0,1,1));
    assert(!rbd_show(buf,sizeof pixels,0,2,1,1));
    assert(queued && !pending.x && !pending.y && pending.r==5 && pending.b==3);
    // Delayed, mismatched and duplicate callbacks cannot free the active page.
    for (unsigned i=1;i<=256;i++) {
        submitted=&pages[(i-1)&1]; cookie=i; until=millis()+2000;
        assert(submitted!=scanning && complete_page(0)<0 && complete_page(i+1)<0 && until);
        assert(!complete_page(i) && scanning==&pages[(i-1)&1] && !submitted && !until);
        assert(complete_page(i)<0);
    }
    crtc=97;
    assert(valid_flip(97,7,6,7) && valid_flip(97,0,UINT32_MAX,1));
    assert(!valid_flip(0,7,6,7) && !valid_flip(97,7,7,8));
    assert(!valid_flip(97,7,8,8) && !valid_flip(97,8,7,7));
    assert(valid_flip(97,INT32_MAX,0,INT32_MAX));
    assert(!valid_flip(97,1u<<31,0,1u<<31) && !valid_flip(97,1,0,1+(1u<<31)));
    submitted=scanning;
    assert(complete_page(cookie)<0);
    submitted=scanning=NULL;
    // An overlay-only flip must retire the old image exactly once. The
    // primary plane stays live. No GL or DRM device needed for this model.
    int ack[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,ack));
    RbdClientWin peer={.epoch=13,.release_evfd=ack[0]};
    scan.fb=5; scan.next=6; scan.changing=1; scan.ack=&peer;
    scanning=pages; cookie=257; until=millis();
    // A successful poll can still return control after the deadline.
    assert(complete_page(cookie)<0 && scan.ack && scan.changing && scan.fb==5);
    until=millis()+2000;
    uint64_t event;
    assert(complete_page(256)<0 && scan.fb==5 && scan.ack);
    assert(recv(ack[1],&event,sizeof event,MSG_DONTWAIT)<0 && errno==EAGAIN);
    assert(!complete_page(257) && scan.fb==6 && scanning==pages && !scan.ack);
    assert(recv(ack[1],&event,sizeof event,MSG_DONTWAIT)==sizeof event && event==((13ULL<<32)|1));
    assert(complete_page(257)<0 && !until);
    close(ack[0]);close(ack[1]);
    scan.plane=41; scan.fb_id=1; scan.x_id=2; scan.y_id=3;
    set_overlay(NULL,9,123,45);
    assert(properties[1]==9 && properties[2]==123 && properties[3]==45);
    scan.fb=0; scanning=NULL;
    // Under continuous primary damage, a waiting game gets one turn.
    struct client *game=clients+APP_END;
    struct pollfd turn;
    game->front=buf; game->pidfd=-1; game->panel.win.sock=queue[0];
    assert(!game_turn(1,&turn));
    assert(send(queue[1],"g",1,0)==1);
    // A second F12 cannot skip a queued disable. The waiting request
    // remains readable when the retirement completes.
    scan.fb=6;
    assert(!rbd_game(0) && !game_turn(1,&turn));
    assert(!rbd_game(1) && !game_turn(1,&turn));
    scan.next=0; scan.changing=1; until=millis()+2000;
    assert(!complete_page(cookie) && !scan.disable && !scan.fb);
    assert(!rbd_game(0));
    assert(!game_turn(0,&turn) && game_turn(1,&turn) && (turn.revents&POLLIN));
    assert(recv(turn.fd,data,1,0)==1 && data[0]=='g');
    // Disconnect before the first direct frame reaches the display.
    game->front=malloc(1);
    game->panel.win=(RbdClientWin){.sock=dup(queue[0]),.memfd={-1,-1},.release_evfd=-1};
    assert(game->front && game->panel.win.sock>=0);
    scan.changing=1; scan.next=7; scan.ack=&game->panel.win;
    until=millis()+2000;
    assert(!rbd_stop(APP_END) && !scan.ack && scan.disable);
    assert(!complete_page(cookie) && scan.fb==7 && retiring_overlay());
    scan.next=0; scan.changing=1; until=millis()+2000;
    assert(!complete_page(cookie) && !scan.fb && !scan.disable);
    assert(queued==DAMAGE && rbd_next(data,sizeof data)==200 && queued==REBORROW);
    headless=1; until=0; queued=0;
    // Supersede motion, preserving both sides of a button transition.
    assert(send(queue[1],"pointer 0 0",11,0)==11);
    assert(send(queue[1],"pointer 1 1",11,0)==11);
    assert(send(queue[1],"down",4,0)==4);
    assert(send(queue[1],"pointer 2 2",11,0)==11);
    assert(rbd_next(data,sizeof data)==11 && !memcmp(data,"pointer 1 1",11));
    assert(rbd_next(data,sizeof data)==4 && !memcmp(data,"down",4));
    assert(rbd_next(data,sizeof data)==11 && !memcmp(data,"pointer 2 2",11));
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
    struct pollfd f={sensor,POLLIN,0};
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
    uint32_t cursor[25]={0};
    struct page target={.pitch=20,.data=(uint8_t *)cursor};
    H=5;
    assert(!rbd_cursor(0,0));
    draw_cursor(&target);
    assert(cursor[20]==0x050505 && cursor[21]==0x3f3f3f);
    assert(send(queue[1],"tray",4,0)==4);
    assert(rbd_next(data,sizeof data)==206 && !dimmed && dim_due);
    assert(output_rgb(0xff8041)==0xff8041);
    assert(rbd_next(data,sizeof data)==4 && !memcmp(data,"tray",4));
    assert(rbd_minute(0)<0 && !dim_due);
}
