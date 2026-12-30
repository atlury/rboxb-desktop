#define _GNU_SOURCE
#include "rbd_scene.h"
#include <errno.h>
#include <unistd.h>
#include <string.h>
#include <sys/socket.h>

int rbd_actionable(const RbdNode *n) {
    unsigned extra;
    switch (n->role) {
        case RBD_ROLE_BUTTON: extra=RBD_FLAG_SWITCH; break;
        case RBD_ROLE_ROW: case RBD_ROLE_TAB: extra=RBD_FLAG_SELECTED; break;
        case RBD_ROLE_CHECK: extra=RBD_FLAG_SELECTED|RBD_FLAG_CHECKED; break;
        default: return 0;
    }
    return (n->flags&~extra)==(RBD_FLAG_VISIBLE|RBD_FLAG_ENABLED);
}

static int valid_node(const RbdNode *n) {
    if (n->role==RBD_ROLE_LABEL || n->role==RBD_ROLE_FIELD)
        return (n->flags&~(RBD_FLAG_OPTION|RBD_FLAG_NOTICE|RBD_FLAG_ENABLED))==RBD_FLAG_VISIBLE;
    return (n->role==RBD_ROLE_BUTTON && n->flags==RBD_FLAG_VISIBLE) || rbd_actionable(n);
}

// Consume at most one packet per ready panel. Disconnect the panel on a negative result.
int rbd_receive(RbdPanel *p, uint8_t *scene, size_t stride, size_t bytes) {
    RbdClientWin *w=&p->win;
    RbdWireHdr h;
    int flags=MSG_TRUNC|MSG_DONTWAIT;
    const size_t row=(size_t)w->width*4;
    if (!scene || !row || !w->height || stride<row || bytes<row ||
        w->height-1>(bytes-row)/stride || w->size!=row*w->height) return -1;
    if (p->awaiting) {
        if (TEMP_FAILURE_RETRY(recv(w->sock,p->staging,p->awaiting,flags))!=p->awaiting) return -1;
        unsigned count=p->awaiting/sizeof(RbdNode);
        for (unsigned i=0;i<count;i++) {
            const RbdNode *n=&p->staging[i];
            if (n->depth || n->subtree_len!=1 || !n->name[0] || !memchr(n->name,0,sizeof n->name) ||
                !valid_node(n) ||
                n->x1<0 || n->y1<0 ||
                n->x2<=n->x1 || n->y2<=n->y1 || (unsigned)n->x2>w->width || (unsigned)n->y2>w->height) return -1;
            for (const unsigned char *s=(const unsigned char *)n->name;*s;s++)
                if (*s<32 || *s>126) return -1;
            for (unsigned j=0;j<i;j++) if (!strcmp(n->name,p->staging[j].name)) return -1;
        }
        p->staged=count;
        p->awaiting=0;
        return 0;
    }
    if (TEMP_FAILURE_RETRY(recv(w->sock,&h,sizeof h,flags))!=sizeof h || h.magic!=RBD_PROTO_MAGIC ||
        h.win_id!=w->win_id) return -1;
    if (h.op==RBD_OP_TREE) {
        if (p->staged || h.epoch!=w->epoch || !h.len || h.len>sizeof p->staging ||
            h.len%sizeof(RbdNode)) return -1;
        p->awaiting=h.len;
        return 0;
    }
    if (h.op!=RBD_OP_COMMIT || w->epoch==UINT32_MAX || h.epoch!=w->epoch+1 ||
        h.len!=w->back) return -1;
    if (p->recording) {
        // Snapshot the length once. Never trust the renderer's shared bytes after release.
        const uint8_t *src=w->pixels[w->back];
        uint32_t n;
        if (w->size<RBD_DRAW_HEADER) return -1;
        memcpy(&n,src,sizeof n);
        if (n>RBD_DRAW_LIMIT || n>w->size-RBD_DRAW_HEADER) return -1;
        memcpy(p->value,src+4,128);
        p->value[128]=0;
        for (unsigned i=0;p->value[i];i++) if (p->value[i]<32 || p->value[i]>126) return -1;
        memcpy(scene,src+RBD_DRAW_HEADER,n);
        if (n && (n<44 || memcmp(scene,"RBV1",4) || scene[4]+256u*scene[5]!=w->width ||
            scene[6]+256u*scene[7]!=w->height || scene[n-1])) return -1;
        p->drawing=n;
    } else for (unsigned y=0;y<w->height;y++)
        memcpy(scene+y*stride,w->pixels[w->back]+y*row,row);
    // A tree is authoritative only with its corresponding commit.
    p->count=p->staged;
    memcpy(p->nodes,p->staging,p->count*sizeof(RbdNode));
    p->staged=0;
    w->epoch=h.epoch;
    w->back^=1;
    return rbd_offer_release(w)?-1:1;
}

int rbd_step(RbdPanel *p, uint8_t *scene, unsigned side) {
    size_t row=PANEL_W*4;
    if (side>1 || p->win.width!=PANEL_W || p->win.height!=PANEL_H) return -1;
    return rbd_receive(p,scene+side*row,row*2,row*(2*PANEL_H-side));
}

// Check an opaque grant and frame again at dispatch. Zero revokes all queued actions.
typedef struct { RbdWireHdr h; char name[32]; } Action;

int rbd_dispatch(RbdPanel *p, uint64_t grant, uint32_t epoch, const char *name) {
    if (!p || !name || !grant || grant!=p->grant || epoch!=p->win.epoch || p->awaiting || p->staged) return 0;
    const RbdNode *target=NULL;
    for (unsigned i=0;i<p->count;i++) {
        if (strcmp(p->nodes[i].name,name)) continue;
        if (target) return 0;
        target=&p->nodes[i];
    }
    if (!target || !rbd_actionable(target)) return 0;
    Action a={{RBD_PROTO_MAGIC,RBD_OP_CLICK,p->win.win_id,epoch,sizeof a.name},{0}};
    memcpy(a.name,name,strlen(name));
    return TEMP_FAILURE_RETRY(send(p->win.sock,&a,sizeof a,MSG_DONTWAIT|MSG_NOSIGNAL))==sizeof a?1:-1;
}

int rbd_action(RbdClientWin *w, const char *name) {
    if (!w || !name) return -1;
    Action a;
    ssize_t n=TEMP_FAILURE_RETRY(recv(w->sock,&a,sizeof a,MSG_TRUNC));
    if (!n) return 0;
    if (n!=sizeof a || a.h.magic!=RBD_PROTO_MAGIC || a.h.op!=RBD_OP_CLICK ||
        a.h.win_id!=w->win_id || a.h.len!=sizeof a.name || !a.h.epoch ||
        a.h.epoch>w->epoch || !memchr(a.name,0,sizeof a.name)) return -1;
    if (a.h.epoch<w->epoch) return RBD_STALE;
    return strcmp(a.name,name)?-1:1;
}

int rbd_toggle(RbdClientWin *w, const char *name, int x, int y, int width, int height, int checked) {
    RbdNode n={.role=RBD_ROLE_BUTTON,.flags=RBD_FLAG_VISIBLE|RBD_FLAG_ENABLED,.subtree_len=1};
    if (!w || !name || !*name || strlen(name)>=sizeof n.name || x<0 || y<0 || width<1 || height<1 ||
        x>PANEL_W-width || y>PANEL_H-height) return -1;
    if (checked>=0) { n.role=RBD_ROLE_CHECK; if (checked) n.flags|=RBD_FLAG_CHECKED; }
    n.x1=x; n.y1=y; n.x2=x+width; n.y2=y+height;
    memcpy(n.name,name,strlen(name));
    return rbd_win_publish_tree(w,&n,1);
}

int rbd_button(RbdClientWin *w, const char *name, int x, int y, int width, int height) {
    return rbd_toggle(w,name,x,y,width,height,-1);
}
