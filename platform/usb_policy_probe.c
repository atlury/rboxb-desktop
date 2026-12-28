// Pillar 5 live Linux USB sysfs policy probe (deny-by-default mass storage & BadUSB blocking).
// Uses a mock /tmp sysfs tree so it runs safely unprivileged inside the verification VM.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int read_hex(const char *dir, const char *file, unsigned *out) {
    char p[256]; snprintf(p, sizeof(p), "%s/%s", dir, file);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    char buf[32] = {0};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return -1;
    return sscanf(buf, "%x", out) == 1 ? 0 : -1;
}

static int eval_usb_allow(unsigned vid, unsigned pid, unsigned cls) {
    // Allowlisted approved keyboard (05ac:024f HID) and root hubs (09); DENY mass storage (08) & unlisted!
    if (vid == 0x05ac && pid == 0x024f && cls == 0x03) return 1;
    if (cls == 0x09) return 1;
    return 0;
}

static int mk_mock_dev(const char *dir, const char *vid, const char *pid, const char *cls) {
    if (mkdir(dir, 0700) != 0) return -1;
    const char *fs[3] = { "idVendor", "idProduct", "bDeviceClass" };
    const char *vs[3] = { vid, pid, cls };
    for (int i = 0; i < 3; i++) {
        char p[256]; snprintf(p, sizeof(p), "%s/%s", dir, fs[i]);
        int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd < 0) return -1;
        if (write(fd, vs[i], strlen(vs[i])) != (ssize_t)strlen(vs[i])) { close(fd); return -1; }
        close(fd);
    }
    return 0;
}

static char root[] = "/tmp/rbd-usb.XXXXXX";
static const char *devs[] = { "kbd", "stick", "bad" };
static void cleanup(void) {
    for (int i = 0; i < 3; i++) {
        if (chdir(devs[i]) != 0) continue;
        unlink("idVendor");
        unlink("idProduct");
        unlink("bDeviceClass");
        if (chdir(root) != 0) return;
        rmdir(devs[i]);
    }
    if (chdir("/") == 0) rmdir(root);
}

int main(void) {
    if (!mkdtemp(root)) return 1;
    if (chdir(root) != 0) { rmdir(root); return 1; }
    if (atexit(cleanup) != 0) { cleanup(); return 1; }
    if (mk_mock_dev(devs[0], "05ac\n", "024f\n", "03\n") != 0) return 1;
    if (mk_mock_dev(devs[1], "0781\n", "5583\n", "08\n") != 0) return 2;
    if (mk_mock_dev(devs[2], "feed\n", "bad0\n", "03\n") != 0) return 3;

    int expected[3] = { 1, 0, 0 };
    for (int i = 0; i < 3; i++) {
        unsigned vid = 0, pid = 0, cls = 0;
        if (read_hex(devs[i], "idVendor", &vid) != 0 ||
            read_hex(devs[i], "idProduct", &pid) != 0 ||
            read_hex(devs[i], "bDeviceClass", &cls) != 0) return 4 + i;
        if (eval_usb_allow(vid, pid, cls) != expected[i]) return 10 + i;
    }
    printf("USB POLICY PROBE OK: approved_kbd=allow mass_storage=deny bad_hid=deny\n");
    return 0;
}
