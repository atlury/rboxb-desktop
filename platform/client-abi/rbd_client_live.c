// Pillar 3 live 2-process Linux proof: double-buffered ping-pong SHM memfd + F_SEAL_SEAL
// + explicit eventfd release fence + F_SEAL_FUTURE_WRITE probe (ZERO Wayland / ZERO X11!).
#define _GNU_SOURCE
#include "rbd_client.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/memfd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef F_SEAL_FUTURE_WRITE
#define F_SEAL_FUTURE_WRITE 0x0010
#endif

int main(void) {
    // Probe kernel F_SEAL_FUTURE_WRITE (Linux 5.1+): seal snapshot fd so new writers get EPERM!
    const char *fw_status = "unsupported";
    int sfd = memfd_create("rbd-fw-test", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (sfd >= 0) {
        if (ftruncate(sfd, 4096) == 0 && fcntl(sfd, F_ADD_SEALS, F_SEAL_FUTURE_WRITE) == 0) {
            uint8_t byte = 42;
            ssize_t wr = write(sfd, &byte, 1);
            if (wr < 0 && errno == EPERM) fw_status = "eperm_ok";
            else return 20;
        }
        close(sfd);
    }

    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) return 1;

    // A stalled peer cannot free a frame. A late, matching release permits progress.
    RbdClientWin t;
    int fd[3];
    RbdWireHdr h;
    RbdClientWin offered;
    if (rbd_win_create(&t, sv[1], 8, 16, 16) || !rbd_accept(&offered,sv[0],16,16) ||
        rbd_recv_attach_dbl(sv[0], &h, fd) || rbd_win_close_requested(&t)) return 21;
    if (rbd_win_commit(&t) || rbd_recv_hdr(sv[0], &h)) return 22;
    if (rbd_win_wait_release(&t, 5) != -1 || errno != ETIMEDOUT || !rbd_win_commit(&t)) return 23;
    if (rbd_server_release(fd[2], h.epoch - 1) || !rbd_win_wait_release(&t, 100) || errno != EPROTO) return 24;
    if (rbd_server_release(fd[2], h.epoch) || rbd_win_wait_release(&t, 100) || !rbd_win_wait_release(&t, 0)) return 25;
    for (int i = 0; i < 3; ++i) close(fd[i]);
    rbd_win_destroy(&t);
    // Only one complete epoch packet may make an offered buffer reusable.
    int pair[2];
    if (socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair) || rbd_offer(&offered,pair[0],9,16,16) ||
        rbd_accept(&t,pair[1],16,16) || rbd_win_commit(&t)) return 28;
    uint64_t release[]={((uint64_t)t.epoch<<32)|1,0};
    if (send(offered.release_evfd,release,sizeof release,0)!=sizeof release ||
        !rbd_win_wait_release(&t,100) || errno!=EPROTO || !t.pending) return 29;
    offered.epoch=t.epoch;
    if (rbd_offer_release(&offered) || rbd_win_wait_release(&t,100) || t.pending) return 30;
    rbd_win_destroy(&offered); rbd_win_destroy(&t);
    close(pair[0]); close(pair[1]);
    // A full, undrained packet queue must expire without committing a frame.
    int queue[2],size=4096;
    if (socketpair(AF_UNIX,SOCK_SEQPACKET,0,queue) ||
        setsockopt(queue[1],SOL_SOCKET,SO_SNDBUF,&size,sizeof size)) return 26;
    int packets=0;
    while (packets<256 && send(queue[1],"x",1,MSG_DONTWAIT)==1) packets++;
    RbdClientWin blocked={.sock=queue[1],.size=4,.win_id=8,.epoch=1};
    if (packets==256 || errno!=EAGAIN || rbd_win_commit(&blocked)!=-1 || errno!=ETIMEDOUT ||
        blocked.pending || blocked.epoch!=1 || blocked.back) return 27;
    close(queue[0]); close(queue[1]);
    pid_t pid = fork();
    if (pid < 0) return 2;
    if (pid == 0) {
        // Simulated Qt6 QPA / GTK4 Gdk client process with ping-pong double buffer!
        close(sv[0]);
        RbdClientWin w;
        if (rbd_win_create(&w, sv[1], 7, 64, 32) != 0) _exit(10);
        memset(rbd_win_back_pixels(&w), 0x11, w.size); // slot 0
        RbdNode tree[2] = {0};
        tree[0].role = RBD_ROLE_WINDOW; tree[0].depth = 0; tree[0].subtree_len = 2;
        tree[0].flags = RBD_FLAG_VISIBLE | RBD_FLAG_ENABLED;
        tree[0].x2 = 64; tree[0].y2 = 32; strncpy(tree[0].name, "PrefsWin", 31);
        tree[1].role = RBD_ROLE_BUTTON; tree[1].depth = 1; tree[1].subtree_len = 1;
        tree[1].flags = RBD_FLAG_VISIBLE | RBD_FLAG_ENABLED;
        tree[1].x1 = 8; tree[1].y1 = 8; tree[1].x2 = 56; tree[1].y2 = 24; strncpy(tree[1].name, "Save", 31);
        if (rbd_win_publish_tree(&w, tree, 2) != 0) _exit(11);
        if (rbd_win_commit(&w) != 0) _exit(12); // commits slot 0, flips back to slot 1!
        // Wait for explicit release fence + semantic CLICK by widget name ("Save")!
        if (rbd_win_wait_release(&w, 2000) != 0) _exit(16);
        RbdWireHdr hdr;
        if (rbd_recv_hdr(sv[1], &hdr) != 0 || hdr.op != RBD_OP_CLICK || hdr.epoch!=w.epoch || hdr.len != 32) _exit(13);
        char cname[32] = {0};
        if (rbd_recv_all(sv[1], cname, 32) != 0 || strcmp(cname, "Save") != 0) _exit(14);
        memset(rbd_win_back_pixels(&w), 0xaa, w.size); // paints slot 1 (slot 0 untouched!)
        if (rbd_win_commit(&w) != 0) _exit(15);
        rbd_win_destroy(&w);
        close(sv[1]);
        _exit(0);
    }

    // Server / compositor side.
    close(sv[1]);
    RbdWireHdr ahdr; int fds[3] = { -1, -1, -1 };
    if (rbd_recv_attach_dbl(sv[0], &ahdr, fds) != 0 || ahdr.op != RBD_OP_ATTACH) return 3;
    int req_seals = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL;
    uint8_t *smap[2] = { NULL, NULL };
    for (int i = 0; i < 2; i++) {
        if ((fcntl(fds[i], F_GET_SEALS, 0) & req_seals) != req_seals) return 4;
        smap[i] = mmap(NULL, ahdr.len, PROT_READ, MAP_SHARED, fds[i], 0);
        if (smap[i] == MAP_FAILED) return 5;
    }

    RbdWireHdr thdr;
    if (rbd_recv_hdr(sv[0], &thdr) != 0 || thdr.op != RBD_OP_TREE || thdr.len != 2 * sizeof(RbdNode)) return 6;
    RbdNode nodes[2];
    if (rbd_recv_all(sv[0], nodes, sizeof(nodes)) != 0 || strcmp(nodes[1].name, "Save") != 0) return 7;
    RbdWireHdr chdr;
    if (rbd_recv_hdr(sv[0], &chdr) != 0 || chdr.op != RBD_OP_COMMIT || chdr.len != 0) return 8;
    if (smap[0][0] != 0x11) return 9;

    // Release explicit fence + dispatch semantic click by name ("Save") — zero pointer guessing!
    if (rbd_server_release(fds[2], chdr.epoch) != 0) return 14;
    if (rbd_send_click(sv[0], ahdr.win_id, chdr.epoch, nodes[1].name) != 0) return 10;
    if (rbd_recv_hdr(sv[0], &chdr) != 0 || chdr.op != RBD_OP_COMMIT || chdr.epoch != 3 || chdr.len != 1) return 11;
    // Slot 1 updated AND slot 0 stayed completely untouched (tear-free double buffering!)
    if (smap[1][0] != 0xaa || smap[0][0] != 0x11) return 12;

    for (int i = 0; i < 2; i++) { munmap(smap[i], ahdr.len); close(fds[i]); }
    close(fds[2]); close(sv[0]);
    int st = 0; while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) return 13;

    printf("RBD CLIENT ABI OK: dblbuf_scm=ok seal_seal=ok future_write=%s release_epoch=ok stale=blocked timeout=ok named_click=Save slots=distinct wayland=none x11=none\n", fw_status);
    return 0;
}
