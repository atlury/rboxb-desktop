#ifndef RBD_CLIENT_H
#define RBD_CLIENT_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Direct zero-Wayland / zero-X11 native client C-ABI for Qt6 QPA & GTK4 Gdk backends.
#define RBD_PROTO_MAGIC 0x32444252U // "RBD2" LE, release events carry the commit epoch
#define RBD_OP_ATTACH   1U
#define RBD_OP_TREE     2U
#define RBD_OP_COMMIT   3U
#define RBD_OP_CLICK    4U
#define RBD_OP_ACK      5U
#define RBD_OP_SCAN     9U  // trusted VC4 peer, len is pitch or zero to retire
#define RBD_OP_TYPED   11U  // keyboard input bound to the observed frame
#define RBD_OP_SEAT    10U  // directed input, never accepted from a renderer
typedef struct { uint16_t type,code; int32_t value; } RbdGameEvent;
enum { RBD_FOCUS=0, RBD_FREE=0, RBD_GRAB=1, RBD_DIRECT=2 };

#define RBD_OP_RESIZE   8U // ordered resize followed by a new buffer offer
#define RBD_OP_INPUT    7U // Private, ordered application input
#define RBD_OP_RELEASE  6U // Buffer-release notification for an accepted epoch

#define RBD_ROLE_WINDOW 0U
#define RBD_ROLE_BUTTON 1U
#define RBD_ROLE_LABEL  2U
#define RBD_ROLE_TAB    3U
#define RBD_ROLE_ROW    4U
#define RBD_ROLE_CHECK  5U
#define RBD_ROLE_FIELD  6U

#define RBD_FLAG_VISIBLE 1U
#define RBD_FLAG_ENABLED 2U
#define RBD_FLAG_OPTION 4U
#define RBD_FLAG_NOTICE 8U
#define RBD_FLAG_SWITCH 16U
#define RBD_FLAG_SELECTED 32U
#define RBD_FLAG_CHECKED 64U
enum { PANEL_NODES=48 };

typedef struct {
    uint32_t magic;
    uint32_t op;
    uint32_t win_id;
    uint32_t epoch;
    uint32_t len;
} RbdWireHdr;

typedef struct {
    uint8_t  role;
    uint8_t  depth;
    uint8_t  subtree_len;
    uint8_t  flags;
    int16_t  x1, y1, x2, y2;
    char     name[32];
} RbdNode;

// Double-buffered ping-pong SHM swapchain (prevents client overwriting scanned-out buffer!).
typedef struct {
    int      sock;
    int      memfd[2];
    int      release_evfd;
    uint8_t *pixels[2];
    uint8_t  back, pending, packet_release;
    size_t   size;
    uint32_t win_id, width, height, epoch;
} RbdClientWin;

// A private scene offers its own buffers. Only the server holds the release writer.
int rbd_offer_release(RbdClientWin *w);
int rbd_offer(RbdClientWin *w, int sock, uint32_t win_id, uint32_t width, uint32_t height);
int rbd_accept(RbdClientWin *w, int sock, uint32_t width, uint32_t height);
int rbd_win_create(RbdClientWin *w, int sock, uint32_t win_id, uint32_t width, uint32_t height);
uint8_t *rbd_win_back_pixels(RbdClientWin *w);
int rbd_win_publish_tree(RbdClientWin *w, const RbdNode *nodes, uint32_t count);
int rbd_win_commit(RbdClientWin *w);
int rbd_win_close_requested(RbdClientWin *w);
// A timeout cancels the wait only. No new commit until release or teardown.
int rbd_win_wait_release(RbdClientWin *w, int timeout_ms);
void rbd_win_destroy(RbdClientWin *w);

// Server-side receive helper for SCM_RIGHTS sealed memfd pair + release eventfd.
int rbd_recv_attach_dbl(int sock, RbdWireHdr *hdr, int out_fds[3]);
int rbd_server_release(int release_evfd, uint32_t epoch);
int rbd_send_click(int sock, uint32_t win_id, uint32_t epoch, const char *widget_name);
int rbd_recv_hdr(int sock, RbdWireHdr *hdr);
int rbd_send_all(int fd, const void *buf, size_t len);
int rbd_recv_all(int fd, void *buf, size_t len);

#ifdef __cplusplus
}
#endif
#endif
