// Interactive PID 1 /init DRM/KMS scanout harness for rboxb-desktop.
// Spawns pure-Blood `/bin/rbd-desk --live-repl` over pipes, renders initial 640x400 RGBA8
// frame onto real dual-head /dev/dri/card0 dumb buffers, opens /dev/input/event*, and
// ROUTES LIVE EVDEV KEYPRESSES DIRECTLY INTO `rbd-desk --live-repl` -> REDRAWS KMS CRTC!
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <linux/input.h>
#include <pthread.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include <linux/ioctl.h>

#define DRM_IOCTL_BASE 'd'
#define DRM_IOW(nr, type)  _IOW(DRM_IOCTL_BASE, nr, type)
#define DRM_IOWR(nr, type) _IOWR(DRM_IOCTL_BASE, nr, type)
#define DRM_CLIENT_CAP_ATOMIC 3
#define DRM_MODE_CURSOR_BO 0x01
#define DRM_MODE_CURSOR_MOVE 0x02

struct drm_set_client_cap { uint64_t capability, value; };
struct drm_mode_modeinfo {
    uint32_t clock;
    uint16_t hdisplay, hsync_start, hsync_end, htotal, hskew;
    uint16_t vdisplay, vsync_start, vsync_end, vtotal, vscan;
    uint32_t vrefresh, flags, type;
    char name[32];
};
struct drm_mode_card_res {
    uint64_t fb_id_ptr, crtc_id_ptr, connector_id_ptr, encoder_id_ptr;
    uint32_t count_fbs, count_crtcs, count_connectors, count_encoders;
    uint32_t min_width, max_width, min_height, max_height;
};
struct drm_mode_crtc {
    uint64_t set_connectors_ptr;
    uint32_t count_connectors, crtc_id, fb_id, x, y, gamma_size, mode_valid;
    struct drm_mode_modeinfo mode;
};
struct drm_mode_get_connector {
    uint64_t encoders_ptr, modes_ptr, props_ptr, prop_values_ptr;
    uint32_t count_modes, count_props, count_encoders;
    uint32_t encoder_id, connector_id, connector_type, connector_type_id;
    uint32_t connection, mm_width, mm_height, subpixel, pad;
};
struct drm_mode_fb_cmd { uint32_t fb_id, width, height, pitch, bpp, depth, handle; };
struct drm_mode_fb_cmd2 {
    uint32_t fb_id, width, height, pixel_format, flags;
    uint32_t handles[4], pitches[4], offsets[4];
    uint64_t modifier[4];
};
struct drm_mode_atomic {
    uint32_t flags, count_objs;
    uint64_t objs_ptr, count_props_ptr, props_ptr, prop_values_ptr, reserved, user_data;
};
#define DRM_FORMAT_XRGB8888 0x34325258U
#define DRM_MODE_ATOMIC_TEST_ONLY 0x0100U
#define DRM_MODE_ATOMIC_NONBLOCK  0x0200U
struct drm_clip_rect { uint16_t x1, y1, x2, y2; };
struct drm_mode_fb_dirty_cmd { uint32_t fb_id, flags, color, num_clips; uint64_t clips_ptr; };
struct drm_mode_create_dumb { uint32_t height, width, bpp, flags, handle, pitch; uint64_t size; };
struct drm_mode_map_dumb { uint32_t handle, pad; uint64_t offset; };
struct drm_mode_destroy_dumb { uint32_t handle; };
struct drm_mode_cursor { uint32_t flags, crtc_id; int32_t x, y; uint32_t width, height, handle; };

#define DRM_IOCTL_SET_CLIENT_CAP    DRM_IOW(0x0D, struct drm_set_client_cap)
#define DRM_IOCTL_MODE_GETRESOURCES DRM_IOWR(0xA0, struct drm_mode_card_res)
#define DRM_IOCTL_MODE_SETCRTC      DRM_IOWR(0xA2, struct drm_mode_crtc)
#define DRM_IOCTL_MODE_CURSOR       DRM_IOWR(0xA3, struct drm_mode_cursor)
#define DRM_IOCTL_MODE_GETCONNECTOR DRM_IOWR(0xA7, struct drm_mode_get_connector)
#define DRM_IOCTL_MODE_ADDFB        DRM_IOWR(0xAE, struct drm_mode_fb_cmd)
#define DRM_IOCTL_MODE_RMFB         DRM_IOWR(0xAF, unsigned int)
#define DRM_IOCTL_MODE_DIRTYFB      DRM_IOWR(0xB1, struct drm_mode_fb_dirty_cmd)
#define DRM_IOCTL_MODE_CREATE_DUMB  DRM_IOWR(0xB2, struct drm_mode_create_dumb)
#define DRM_IOCTL_MODE_MAP_DUMB     DRM_IOWR(0xB3, struct drm_mode_map_dumb)
#define DRM_IOCTL_MODE_DESTROY_DUMB DRM_IOWR(0xB4, struct drm_mode_destroy_dumb)
#define DRM_IOCTL_MODE_ADDFB2       DRM_IOWR(0xB8, struct drm_mode_fb_cmd2)
#define DRM_IOCTL_MODE_ATOMIC       DRM_IOWR(0xBC, struct drm_mode_atomic)

struct drm_buf_info {
    uint8_t *map;
    uint64_t size;
    uint32_t pitch, w, h, fb_id, handle;
};

static void cleanup_drm_buf(int drm, struct drm_buf_info *b) {
    if (!b) return;
    if (b->map && b->map != MAP_FAILED && b->size > 0) {
        munmap(b->map, (size_t)b->size);
    }
    b->map = NULL;
    b->size = 0;
    if (b->fb_id != 0) {
        unsigned int fid = b->fb_id;
        (void)ioctl(drm, DRM_IOCTL_MODE_RMFB, &fid);
        b->fb_id = 0;
    }
    if (b->handle != 0) {
        struct drm_mode_destroy_dumb dreq;
        memset(&dreq, 0, sizeof(dreq));
        dreq.handle = b->handle;
        (void)ioctl(drm, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
        b->handle = 0;
    }
}

static int cmp_str(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int mod_is_allowed(const char *name) {
    // Allowlist check: if /mods/allowlist.txt exists, load ONLY listed basenames!
    FILE *al = fopen("/mods/allowlist.txt", "r");
    if (!al) return 1; // legacy initramfs without manifest keeps booting
    char line[128];
    int ok = 0;
    while (fgets(line, sizeof(line), al)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
        if (l > 0 && strcmp(line, name) == 0) { ok = 1; break; }
    }
    fclose(al);
    return ok;
}

static void load_modules(void) {
    DIR *d = opendir("/mods");
    if (!d) return;
    char *names[128]; int n = 0; struct dirent *de;
    while ((de = readdir(d)) && n < 128) {
        size_t l = strlen(de->d_name);
        if (l > 3 && strcmp(de->d_name + l - 3, ".ko") == 0) {
            if (!mod_is_allowed(de->d_name)) {
                printf("[RBD-MOD-DENY] %s\n", de->d_name);
                continue;
            }
            char *cp = strdup(de->d_name);
            if (cp) names[n++] = cp;
        }
    }
    closedir(d);
    qsort(names, (size_t)n, sizeof(char *), cmp_str);
    for (int i = 0; i < n; i++) {
        char path[256]; snprintf(path, sizeof(path), "/mods/%s", names[i]);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            struct stat st;
            if (fstat(fd, &st) == 0 && st.st_size > 0) {
                uint8_t *buf = malloc((size_t)st.st_size);
                if (buf) {
                    size_t got = 0, want = (size_t)st.st_size;
                    while (got < want) {
                        ssize_t r = read(fd, buf + got, want - got);
                        if (r < 0) { if (errno == EINTR) continue; break; }
                        if (r == 0) break;
                        got += (size_t)r;
                    }
                    if (got == want) {
                        (void)syscall(SYS_init_module, buf, (unsigned long)want, "");
                    }
                    free(buf);
                }
            }
            close(fd);
        }
        free(names[i]);
    }
}

static int probe_evdev(int fds[8]) {
    int count = 0;
    for (int i = 0; i < 8; i++) {
        char path[64]; snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) fds[count++] = fd;
    }
    printf("[RBD-EVDEV-OPEN] count=%d\n", count);
    return count;
}

static int g_to, g_from;
static pid_t renderer;

static int start_live_repl(void) {
    int ip[2], op[2];
    if (pipe2(ip, O_CLOEXEC) != 0) return -1;
    if (pipe2(op, O_CLOEXEC) != 0) { close(ip[0]); close(ip[1]); return -1; }
    pid_t pid = fork();
    if (pid < 0) { close(ip[0]); close(ip[1]); close(op[0]); close(op[1]); return -1; }
    if (pid == 0) {
        if (ip[0] == STDOUT_FILENO) { int t = fcntl(ip[0], F_DUPFD_CLOEXEC, 3); if (t < 0) _exit(126); ip[0] = t; }
        if (ip[0] == STDIN_FILENO) { (void)fcntl(STDIN_FILENO, F_SETFD, 0); }
        else { if (dup2(ip[0], STDIN_FILENO) < 0) _exit(126); close(ip[0]); }
        if (op[1] == STDOUT_FILENO) { (void)fcntl(STDOUT_FILENO, F_SETFD, 0); }
        else { if (dup2(op[1], STDOUT_FILENO) < 0) _exit(126); close(op[1]); }
        close(ip[1]); close(op[0]);
        execl("/bin/rbd-desk", "/bin/rbd-desk", "--live-repl", (char *)NULL);
        _exit(127);
    }
    close(ip[0]); close(op[1]);
    renderer = pid;
    g_to = ip[1]; g_from = op[0];
    signal(SIGPIPE, SIG_IGN);
    return fcntl(g_to, F_SETFL, O_NONBLOCK);
}

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int reply(void *dst, size_t len, int64_t until) {
    struct pollfd p = { g_from, POLLIN, 0 };
    while (len) {
        int64_t left = until - now_ms();
        if (left <= 0) return -1;
        int n = poll(&p, 1, (int)left);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        ssize_t r = read(g_from, dst, len);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        dst = (uint8_t *)dst + r;
        len -= (size_t)r;
    }
    return 0;
}

// One outstanding request. Never display partial data or replay uncertain input.
static int render(const char *cmd, uint8_t *dst, size_t len) {
    char req[48], hdr[5];
    int n = snprintf(req, sizeof(req), "%s%sdamage\n", cmd, *cmd ? "\n" : "");
    int64_t until = now_ms() + 5000;
    if (n <= 0 || n >= (int)sizeof(req)) return -1;
    // The request fits in PIPE_BUF. Retry only if no bytes were delivered.
    for (;;) {
        int64_t left = until - now_ms();
        if (left <= 0) return -1;
        struct pollfd p = { g_to, POLLOUT, 0 };
        int ready = poll(&p, 1, (int)left);
        if (ready < 0 && errno == EINTR) continue;
        if (ready <= 0 || p.revents != POLLOUT) return -1;
        ssize_t sent = write(g_to, req, n);
        if (sent < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (sent != n) return -1;
        break;
    }
    if (!strcmp(cmd, "alttab")) {
        char ack[8];
        if (reply(ack, sizeof(ack), until) || (memcmp(ack, "focus=1\n", 8) && memcmp(ack, "focus=2\n", 8))) return -1;
    } else if (*cmd && (reply(hdr, 3, until) || memcmp(hdr, "ok\n", 3))) return -1;
    if (reply(hdr, 5, until)) return -1;
    if (!memcmp(hdr, "idle\n", 5)) return 0;
    return memcmp(hdr, "rgba\n", 5) || reply(dst, len, until) ? -1 : 1;
}

// The two heads mirror the same scene. Compare cached RAM, never read back scanout.
static unsigned blit_head(struct drm_buf_info *b, const uint8_t *rgba, const uint8_t *old,
                          uint32_t rw, uint32_t rh, int drm) {
    unsigned sc = b->w >= rw * 2 && b->h >= rh * 2 ? 2 : 1;
    unsigned ox = b->w > rw * sc ? (b->w - rw * sc) / 2 : 0;
    unsigned oy = b->h > rh * sc ? (b->h - rh * sc) / 2 : 0;
    struct drm_clip_rect clip = { b->w, b->h, 0, 0 };
    unsigned written = 0;
    for (unsigned y = 0; y < rh && oy+y*sc < b->h; ++y) {
        size_t offset = (size_t)y * rw * 4;
        if (old && !memcmp(rgba+offset, old+offset, rw*4)) continue;
        for (unsigned x = 0; x < rw && ox+x*sc < b->w; ++x) {
            size_t i = offset + 4*x;
            if (old && !memcmp(rgba+i, old+i, 4)) continue;
            uint32_t color = (rgba[i]<<16) | (rgba[i+1]<<8) | rgba[i+2];
            unsigned x0 = ox+x*sc, y0 = oy+y*sc;
            if (x0 < clip.x1) clip.x1 = x0;
            if (y0 < clip.y1) clip.y1 = y0;
            if (x0+sc > clip.x2) clip.x2 = x0+sc;
            clip.y2 = y0+sc;
            for (unsigned j = 0; j < sc; ++j) {
                uint32_t *row = (uint32_t *)(b->map + (size_t)(y0+j)*b->pitch);
                row[x0] = color;
                if (sc == 2) row[x0+1] = color;
            }
            written += sc*sc;
        }
    }
    if (written) {
        struct drm_mode_fb_dirty_cmd d = { .fb_id = b->fb_id, .num_clips = 1, .clips_ptr = (uintptr_t)&clip };
        if (ioctl(drm, DRM_IOCTL_MODE_DIRTYFB, &d) && errno != ENOSYS && errno != EOPNOTSUPP)
            perror("DIRTYFB");
    }
    return written;
}

struct input_queue { struct pollfd devices[8]; int count, out; };

// Single producer. A full queue cancels the interaction instead of dropping a key silently.
static void *input_loop(void *arg) {
    struct input_queue *q = arg;
    uint8_t held[8] = {0};
    for (;;) {
        int n = poll(q->devices, q->count, -1);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) break;
        for (int i = 0; i < q->count; ++i) {
            struct pollfd *p = &q->devices[i];
            if (!p->revents) continue;
            struct input_event ev;
            ssize_t r = read(p->fd, &ev, sizeof(ev));
            if (r < 0 && (errno == EAGAIN || errno == EINTR)) continue;
            if (r != sizeof(ev)) { close(p->fd); p->fd = -1; continue; }
            if (ev.type == EV_SYN && ev.code == SYN_DROPPED) goto cancel;
            if (ev.type != EV_KEY) continue;
            unsigned mod = ev.code == KEY_LEFTCTRL ? 1 : ev.code == KEY_RIGHTCTRL ? 2 :
                           ev.code == KEY_LEFTALT ? 4 : ev.code == KEY_RIGHTALT ? 8 : 0;
            if (mod) {
                if (ev.value) held[i] |= mod; else held[i] &= ~mod;
                continue;
            }
            if (ev.value != 1) continue;
            if ((held[i] & 3) && ev.code == KEY_P) ev.code = KEY_F1;
            else if ((held[i] & 12) && ev.code == KEY_TAB) ev.code = KEY_NEXT;
            else if (held[i]) continue;
            if (TEMP_FAILURE_RETRY(write(q->out, &ev.code, sizeof(ev.code))) != sizeof(ev.code)) goto cancel;
        }
    }
cancel:
    close(q->out);
    return NULL;
}

static const char *evdev_to_cmd(uint16_t code, char key[6]) {
    if (code == KEY_NEXT) return "alttab";
    if (code == KEY_F1) return "palette";
    if (code == KEY_SPACE) return "key space";
    if (code == KEY_TAB) return "key tab";
    if (code == KEY_ESC) return "key esc";
    if (code == KEY_BACKSPACE) return "key backspace";
    if (code >= KEY_Q && code <= KEY_P) key[4] = "qwertyuiop"[code - KEY_Q];
    else if (code >= KEY_A && code <= KEY_L) key[4] = "asdfghjkl"[code - KEY_A];
    else if (code >= KEY_Z && code <= KEY_M) key[4] = "zxcvbnm"[code - KEY_Z];
    else return NULL;
    return key;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    mkdir("/dev", 0755); mkdir("/proc", 0555); mkdir("/sys", 0555);
    mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);

    printf("[RBD-KMS] PID 1 starting (rboxb-desktop)\n");
    load_modules();
    usleep(300000);
    int evfds[8]; int ev_count = probe_evdev(evfds);

    int drm = -1;
    for (int t = 0; t < 40 && drm < 0; t++) {
        drm = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
        if (drm < 0) usleep(100000);
    }
    if (drm < 0) { printf("[RBD-KMS-FAIL] open /dev/dri/card0\n"); for (;;) pause(); }

    struct drm_set_client_cap acap = { DRM_CLIENT_CAP_ATOMIC, 1 };
    int atomic_ok = (ioctl(drm, DRM_IOCTL_SET_CLIENT_CAP, &acap) == 0);
    if (start_live_repl() != 0) { printf("[RBD-KMS-FAIL] spawn rbd-desk --live-repl\n"); for (;;) pause(); }

    struct drm_mode_card_res res; memset(&res, 0, sizeof(res));
    if (ioctl(drm, DRM_IOCTL_MODE_GETRESOURCES, &res) != 0) {
        printf("[RBD-KMS-FAIL] GETRESOURCES count\n"); for (;;) pause();
    }
    uint32_t conns[16] = {0}, crtcs[16] = {0}, encs[16] = {0};
    res.count_fbs = 0;
    res.connector_id_ptr = (uint64_t)(uintptr_t)conns;
    res.crtc_id_ptr = (uint64_t)(uintptr_t)crtcs;
    res.encoder_id_ptr = (uint64_t)(uintptr_t)encs;
    if (res.count_connectors > 16) res.count_connectors = 16;
    if (res.count_crtcs > 16) res.count_crtcs = 16;
    if (res.count_encoders > 16) res.count_encoders = 16;
    if (ioctl(drm, DRM_IOCTL_MODE_GETRESOURCES, &res) != 0) {
        printf("[RBD-KMS-FAIL] GETRESOURCES fill\n"); for (;;) pause();
    }
    // Re-clamp after fill ioctl in case a display hotplugged between count and fill!
    if (res.count_connectors > 16) res.count_connectors = 16;
    if (res.count_crtcs > 16) res.count_crtcs = 16;
    if (res.count_encoders > 16) res.count_encoders = 16;

    const uint32_t rw = 640, rh = 400;
    size_t rsz = (size_t)rw * rh * 4;
    uint8_t *rgba = malloc(rsz), *next = malloc(rsz);
    if (!rgba || !next || render("", rgba, rsz) != 1) goto fail;

    struct drm_buf_info head_bufs[2];
    memset(head_bufs, 0, sizeof(head_bufs));
    int heads = 0;
    for (uint32_t i = 0; i < res.count_connectors && (uint32_t)heads < res.count_crtcs && heads < 2; i++) {
        struct drm_mode_get_connector conn; struct drm_mode_modeinfo modes[32];
        memset(&conn, 0, sizeof(conn)); conn.connector_id = conns[i];
        if (ioctl(drm, DRM_IOCTL_MODE_GETCONNECTOR, &conn) != 0) continue;
        if (conn.connection == 1 && conn.count_modes > 0) {
            uint32_t mc = conn.count_modes > 32 ? 32 : conn.count_modes;
            uint32_t props[32]; uint64_t pvals[32]; uint32_t cencs[16];
            conn.count_modes = mc; conn.modes_ptr = (uint64_t)(uintptr_t)modes;
            conn.count_props = conn.count_props > 32 ? 32 : conn.count_props;
            conn.props_ptr = (uint64_t)(uintptr_t)props;
            conn.prop_values_ptr = (uint64_t)(uintptr_t)pvals;
            conn.count_encoders = conn.count_encoders > 16 ? 16 : conn.count_encoders;
            conn.encoders_ptr = (uint64_t)(uintptr_t)cencs;
            if (ioctl(drm, DRM_IOCTL_MODE_GETCONNECTOR, &conn) != 0 || conn.count_modes == 0) continue;
            if (modes[0].hdisplay == 0 || modes[0].vdisplay == 0) continue;

            struct drm_mode_create_dumb creq; memset(&creq, 0, sizeof(creq));
            creq.width = modes[0].hdisplay; creq.height = modes[0].vdisplay; creq.bpp = 32;
            if (ioctl(drm, DRM_IOCTL_MODE_CREATE_DUMB, &creq) != 0) continue;
            struct drm_buf_info bi; memset(&bi, 0, sizeof(bi));
            bi.handle = creq.handle; bi.size = creq.size; bi.pitch = creq.pitch;
            bi.w = modes[0].hdisplay; bi.h = modes[0].vdisplay;
            if ((uint64_t)creq.pitch < (uint64_t)bi.w * 4 || (creq.pitch & 3) != 0 || creq.size < (uint64_t)creq.pitch * bi.h) {
                cleanup_drm_buf(drm, &bi); continue;
            }

            // Prefer modern DRM ADDFB2 (explicit XRGB8888 FourCC, modifier-ready); fallback to legacy ADDFB.
            uint32_t fb_id = 0;
            struct drm_mode_fb_cmd2 fb2; memset(&fb2, 0, sizeof(fb2));
            fb2.width = modes[0].hdisplay; fb2.height = modes[0].vdisplay;
            fb2.pixel_format = DRM_FORMAT_XRGB8888;
            fb2.handles[0] = creq.handle; fb2.pitches[0] = creq.pitch;
            if (ioctl(drm, DRM_IOCTL_MODE_ADDFB2, &fb2) == 0 && fb2.fb_id != 0) {
                fb_id = fb2.fb_id;
            } else {
                struct drm_mode_fb_cmd fb; memset(&fb, 0, sizeof(fb));
                fb.width = modes[0].hdisplay; fb.height = modes[0].vdisplay;
                fb.pitch = creq.pitch; fb.bpp = 32; fb.depth = 24; fb.handle = creq.handle;
                if (ioctl(drm, DRM_IOCTL_MODE_ADDFB, &fb) != 0) { cleanup_drm_buf(drm, &bi); continue; }
                fb_id = fb.fb_id;
            }
            bi.fb_id = fb_id;

            struct drm_mode_map_dumb mreq; memset(&mreq, 0, sizeof(mreq)); mreq.handle = creq.handle;
            if (ioctl(drm, DRM_IOCTL_MODE_MAP_DUMB, &mreq) != 0) { cleanup_drm_buf(drm, &bi); continue; }
            uint8_t *map = mmap(0, creq.size, PROT_READ | PROT_WRITE, MAP_SHARED, drm, (off_t)mreq.offset);
            if (map == MAP_FAILED) { cleanup_drm_buf(drm, &bi); continue; }
            bi.map = map;

            memset(map, heads == 0 ? 0x20 : 0x10, creq.size);
            blit_head(&bi, rgba, NULL, rw, rh, drm);
            struct drm_mode_crtc crtc; memset(&crtc, 0, sizeof(crtc));
            crtc.crtc_id = crtcs[heads]; crtc.fb_id = fb_id;
            crtc.set_connectors_ptr = (uint64_t)(uintptr_t)&conn.connector_id;
            crtc.count_connectors = 1; crtc.mode = modes[0]; crtc.mode_valid = 1;
            if (ioctl(drm, DRM_IOCTL_MODE_SETCRTC, &crtc) != 0) { cleanup_drm_buf(drm, &bi); continue; }
            head_bufs[heads] = bi;
            printf("[RBD-KMS-HEAD] head=%d crtc=%u conn=%u fb=%u mode=%ux%u\n",
                   heads, crtcs[heads], conn.connector_id, fb_id, modes[0].hdisplay, modes[0].vdisplay);
            heads++;
        }
    }
    if (!head_bufs[0].map) { printf("[RBD-KMS-FAIL] no head0\n"); for (;;) pause(); }
    int keys[2];
    struct input_queue q = { .count = ev_count };
    for (int i = 0; i < ev_count; i++) q.devices[i] = (struct pollfd){ evfds[i], POLLIN, 0 };
    pthread_t input;
    if (pipe2(keys, O_CLOEXEC) || fcntl(keys[1], F_SETFL, O_NONBLOCK)) goto fail;
    q.out = keys[1];
    if (pthread_create(&input, NULL, input_loop, &q)) goto fail;
    struct sched_param sp = { .sched_priority = 10 };
    int rt = pthread_setschedparam(input, SCHED_FIFO, &sp) == 0;
    printf("[RBD-KMS-SCANOUT-READY] heads=%d evdev=%d atomic=%d input=%s\n",
           heads, ev_count, atomic_ok, rt ? "fifo" : "normal");
    unsigned redraws = 0;
    for (;;) {
        uint16_t code;
        struct pollfd wait[] = {{ keys[0], POLLIN, 0 }, { g_from, 0, 0 }};
        int n = poll(wait, 2, -1);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 || wait[1].revents || wait[0].revents != POLLIN || TEMP_FAILURE_RETRY(read(keys[0], &code, sizeof(code))) != sizeof(code)) break;
        if (code == KEY_F12 && heads == 2) {
            struct drm_mode_crtc off = { .crtc_id = crtcs[1] };
            if (ioctl(drm, DRM_IOCTL_MODE_SETCRTC, &off)) continue;
            cleanup_drm_buf(drm, &head_bufs[1]);
            heads = 1;
            printf("[RBD-KMS-HOTUNPLUG] head=1 off active_heads=1\n");
            continue;
        }
        char key[6] = "key ?";
        const char *cmd = evdev_to_cmd(code, key);
        if (!cmd) continue;
        int result = render(cmd, next, rsz);
        if (result < 0) break;
        if (!result) continue;
        unsigned written = 0;
        for (int i = 0; i < heads; ++i) written += blit_head(&head_bufs[i], next, rgba, rw, rh, drm);
        uint8_t *temp = next; next = rgba; rgba = temp;
        printf("[RBD-KMS-REDRAW] count=%u pixels=%u heads=%d\n", ++redraws, written, heads);
    }
fail:
    printf("[RBD-KMS-FAIL] input or renderer unavailable, last frame retained\n");
    kill(renderer, SIGKILL);
    waitpid(renderer, NULL, 0);
    for (;;) pause();
}
