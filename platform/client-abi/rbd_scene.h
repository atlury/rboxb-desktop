#ifndef RBD_SCENE_H
#define RBD_SCENE_H
#include "rbd_client.h"

// Private 640x400 scene, two independent panels. One trusted owner per scene.
enum { PANEL_W=320, PANEL_H=400 };
typedef struct {
    RbdClientWin win;
    RbdNode nodes[PANEL_NODES], staging[PANEL_NODES];
    unsigned count, staged, awaiting;
    unsigned recording, drawing;
    char value[129];
    uint64_t grant;
} RbdPanel;

#ifdef __cplusplus
extern "C" {
#endif
enum { RBD_DRAW_LIMIT=131072, RBD_DRAW_HEADER=132 };
int rbd_actionable(const RbdNode *n);
int rbd_receive(RbdPanel *p, uint8_t *scene, size_t stride, size_t bytes);
int rbd_step(RbdPanel *p, uint8_t *scene, unsigned side);
int rbd_dispatch(RbdPanel *p, uint64_t grant, uint32_t epoch, const char *name);
int rbd_toggle(RbdClientWin *w, const char *name, int x, int y, int width, int height, int checked);
int rbd_button(RbdClientWin *w, const char *name, int x, int y, int width, int height);
enum { RBD_STALE=2 };
int rbd_action(RbdClientWin *w, const char *name);
#ifdef __cplusplus
}
#endif
#endif
