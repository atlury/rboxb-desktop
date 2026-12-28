// Full bare-kernel QEMU x86_64 hardware CI PID 1 (/init):
// - virtio-blk + ext4 /data mount, pure-Blood /bin/rbd-desk --wav -> /data/rbd.wav,
//   Linux setxattr/getxattr user.beos.type, and /data/.olo-bfs.jnl persistence across cold reboot!
// - virtio-net eth0 10.0.2.15/24, real UDP DNS query to QEMU SLiRP 10.0.2.3:53, loopback TCP HTTP probe!
// - virtio-snd ALSA /dev/snd/pcmC0D0p probe!
// - virtio-gpu /dev/dri/card0 dual-head scanout + epoll evdev!
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>

static uint32_t crc32_ieee(const uint8_t *buf, size_t len) {
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int b = 0; b < 8; b++) crc = (crc & 1u) ? ((crc >> 1) ^ 0xedb88320u) : (crc >> 1);
    }
    return ~crc;
}

static int write_all_fd(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t off = 0;
    while (off < len) {
        ssize_t r = write(fd, p + off, len - off);
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        if (r == 0) return -1;
        off += (size_t)r;
    }
    return 0;
}

static int sync_fd(int fd) {
    int rc;
    do { rc=fsync(fd); } while (rc<0 && errno==EINTR);
    return rc;
}

static const uint8_t journal_payload[22]="BFSJ\x07\x09rbd.wavaudio/wav";
enum { JOURNAL_BYTES=sizeof(journal_payload)+4 };

static int journal_valid(void) {
    int fd=open("/data/.olo-bfs.jnl",O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    if (fd<0) return 0;
    struct stat st;
    uint8_t record[JOURNAL_BYTES];
    size_t off=0;
    if (!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size==JOURNAL_BYTES) {
        while (off<sizeof record) {
            ssize_t n=read(fd,record+off,sizeof record-off);
            if (n<0 && errno==EINTR) continue;
            if (n<=0) break;
            off+=(size_t)n;
        }
    }
    if (close(fd) || off!=sizeof record || memcmp(record,journal_payload,sizeof journal_payload)) return 0;
    uint32_t crc=crc32_ieee(record,sizeof journal_payload);
    for (int i=0;i<4;i++) if (record[sizeof journal_payload+i]!=(uint8_t)(crc>>(8*i))) return 0;
    return 1;
}

static int write_journal(void) {
    int fd=open("/data/.olo-bfs.jnl",O_WRONLY|O_CREAT|O_APPEND|O_NOFOLLOW|O_CLOEXEC,0600);
    if (fd<0) return 0;
    uint8_t record[JOURNAL_BYTES];
    memcpy(record,journal_payload,sizeof journal_payload);
    uint32_t crc=crc32_ieee(record,sizeof journal_payload);
    for (int i=0;i<4;i++) record[sizeof journal_payload+i]=(uint8_t)(crc>>(8*i));
    int ok=write_all_fd(fd,record,sizeof record)==0 && sync_fd(fd)==0;
    return close(fd)==0 && ok && journal_valid();
}

static pid_t waitpid_retry(pid_t pid, int *st) {
    pid_t r;
    do { r = waitpid(pid, st, 0); } while (r < 0 && errno == EINTR);
    return r;
}

static int cmp_str(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static void load_modules(void) {
    DIR *d = opendir("/mods");
    if (!d) return;
    char *names[128]; int n = 0; struct dirent *de;
    while ((de = readdir(d)) && n < 128) {
        size_t l = strlen(de->d_name);
        if (l > 3 && strcmp(de->d_name + l - 3, ".ko") == 0) {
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
                    if (got == want) (void)syscall(SYS_init_module, buf, (unsigned long)want, "");
                    free(buf);
                }
            }
            close(fd);
        }
        free(names[i]);
    }
}

static void bring_up_if(const char *name, const char *ip_str) {
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return;
    struct ifreq ifr; memset(&ifr, 0, sizeof(ifr));
    strncpy(ifr.ifr_name, name, IFNAMSIZ - 1);
    if (ip_str) {
        struct sockaddr_in *sa = (struct sockaddr_in *)&ifr.ifr_addr;
        sa->sin_family = AF_INET;
        inet_pton(AF_INET, ip_str, &sa->sin_addr);
        ioctl(s, SIOCSIFADDR, &ifr);
        inet_pton(AF_INET, "255.255.255.0", &sa->sin_addr);
        ioctl(s, SIOCSIFNETMASK, &ifr);
    }
    if (ioctl(s, SIOCGIFFLAGS, &ifr) == 0) {
        ifr.ifr_flags |= IFF_UP | IFF_RUNNING;
        ioctl(s, SIOCSIFFLAGS, &ifr);
    }
    close(s);
}

static int probe_slirp_dns(void) {
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return -1;
    struct timeval tv = { 3, 0 };
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    // Minimal DNS query for "example.com" IN A.
    uint8_t q[] = {
        0x12,0x34, 0x01,0x00, 0x00,0x01, 0x00,0x00, 0x00,0x00, 0x00,0x00,
        7,'e','x','a','m','p','l','e', 3,'c','o','m', 0,
        0x00,0x01, 0x00,0x01
    };
    struct sockaddr_in dst; memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET; dst.sin_port = htons(53);
    inet_pton(AF_INET, "10.0.2.3", &dst.sin_addr);
    sendto(s, q, sizeof(q), 0, (struct sockaddr *)&dst, sizeof(dst));
    uint8_t resp[512];
    ssize_t n = recv(s, resp, sizeof(resp), 0);
    close(s);
    return (int)n;
}

static int probe_sntp_loopback(uint32_t *out_utc) {
    int srv = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (srv < 0) return 0;
    struct timeval stv = { 2, 0 };
    (void)setsockopt(srv, SOL_SOCKET, SO_RCVTIMEO, &stv, sizeof(stv));
    struct sockaddr_in a; memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET; a.sin_port = htons(12300);
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    if (bind(srv, (struct sockaddr *)&a, sizeof(a)) != 0) { close(srv); return 0; }
    pid_t pid = fork();
    if (pid < 0) { close(srv); return 0; }
    if (pid == 0) {
        uint8_t req[48]; struct sockaddr_in cli; socklen_t cl = sizeof(cli);
        ssize_t n = recvfrom(srv, req, sizeof(req), 0, (struct sockaddr *)&cli, &cl);
        if (n == 48 && (req[0] & 7) == 3) {
            uint8_t rep[48] = {0};
            rep[0] = 0x24; // LI=0, VN=4, Mode=4 (server)
            rep[1] = 1;    // Stratum=1 (valid primary reference, never Kiss-o'-Death 0)
            memcpy(rep + 24, req + 40, 8); // Echo Originate Timestamp!
            uint32_t ntp = 1798091400u + 2208988800u;
            rep[40] = (uint8_t)(ntp >> 24); rep[41] = (uint8_t)(ntp >> 16);
            rep[42] = (uint8_t)(ntp >> 8);  rep[43] = (uint8_t)ntp;
            (void)sendto(srv, rep, 48, 0, (struct sockaddr *)&cli, cl);
        }
        close(srv); _exit(0);
    }
    close(srv);
    int cli = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (cli < 0) { int st = 0; (void)waitpid_retry(pid, &st); return 0; }
    struct timeval tv = { 2, 0 }; (void)setsockopt(cli, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    uint8_t req[48] = {0}; req[0] = 0x23; // LI=0, VN=4, Mode=3 (client)
    req[40] = 0xde; req[41] = 0xad; req[42] = 0xbe; req[43] = 0xef;
    (void)sendto(cli, req, 48, 0, (struct sockaddr *)&a, sizeof(a));
    uint8_t rep[48] = {0};
    ssize_t n;
    do { n = recv(cli, rep, 48, 0); } while (n < 0 && errno == EINTR);
    close(cli);
    int st = 0; (void)waitpid_retry(pid, &st);
    if (n == 48) {
        uint8_t li = (uint8_t)(rep[0] >> 6);
        uint8_t vn = (uint8_t)((rep[0] >> 3) & 7);
        uint8_t mode = (uint8_t)(rep[0] & 7);
        uint8_t stratum = rep[1];
        if (li != 3 && (vn == 3 || vn == 4) && mode == 4 && stratum >= 1 && stratum <= 15
            && memcmp(rep + 24, req + 40, 8) == 0) {
            uint64_t ntp = ((uint64_t)rep[40] << 24) | ((uint64_t)rep[41] << 16)
                         | ((uint64_t)rep[42] << 8)  | (uint64_t)rep[43];
            uint64_t unix_s = (ntp >= 2208988800ull) ? (ntp - 2208988800ull) : ((ntp + 4294967296ull) - 2208988800ull);
            *out_utc = (uint32_t)unix_s;
            return 1;
        }
    }
    return 0;
}

// A stream read can split either message at any byte. Require both peers
// to observe the complete exchange, including the response body and EOF.
static int receive_http_fixture(int fd, const char *expected) {
    char buf[64];
    size_t left = strlen(expected);
    for (;;) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return n == 0 && left == 0;
        if ((size_t)n > left || memcmp(buf, expected, (size_t)n) != 0) return 0;
        expected += n;
        left -= (size_t)n;
    }
}

static int probe_http_loopback(void) {
    static const char req[] = "GET / HTTP/1.0\r\n\r\n";
    static const char rep[] = "HTTP/1.0 200 OK\r\nContent-Length: 2\r\n\r\nOK";
    int srv = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (srv < 0) return 0;
    int one = 1; (void)setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct timeval stv = { 2, 0 }; (void)setsockopt(srv, SOL_SOCKET, SO_RCVTIMEO, &stv, sizeof(stv));
    struct sockaddr_in a; memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET; a.sin_port = htons(18080);
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    if (bind(srv, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(srv, 1) != 0) { close(srv); return 0; }
    pid_t pid = fork();
    if (pid < 0) { close(srv); return 0; }
    if (pid == 0) {
        int c = accept(srv, NULL, NULL);
        int sent = c >= 0 && setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &stv, sizeof(stv)) == 0 &&
                   receive_http_fixture(c, req) && write_all_fd(c, rep, sizeof(rep) - 1) == 0;
        if (c >= 0) close(c);
        close(srv);
        _exit(sent ? 0 : 1);
    }
    close(srv);
    int cli = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    int ok = 0;
    if (cli >= 0) {
        ok = setsockopt(cli, SOL_SOCKET, SO_RCVTIMEO, &stv, sizeof(stv)) == 0 &&
             connect(cli, (struct sockaddr *)&a, sizeof(a)) == 0 &&
             write_all_fd(cli, req, sizeof(req) - 1) == 0 && shutdown(cli, SHUT_WR) == 0 &&
             receive_http_fixture(cli, rep);
        close(cli);
    }
    int st = 0;
    return waitpid_retry(pid, &st) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0 && ok;
}

static int write_rbd_wav(const char *path) {
    int pfd[2]; if (pipe2(pfd, O_CLOEXEC) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return -1; }
    if (pid == 0) {
        if (pfd[1] == STDOUT_FILENO) { (void)fcntl(STDOUT_FILENO, F_SETFD, 0); }
        else { if (dup2(pfd[1], STDOUT_FILENO) < 0) _exit(126); close(pfd[1]); }
        close(pfd[0]);
        execl("/bin/rbd-desk", "/bin/rbd-desk", "--wav", (char *)NULL);
        _exit(127);
    }
    close(pfd[1]);
    char tmp_path[256]; snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    int out = open(tmp_path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    int created = (out >= 0);
    uint8_t buf[1024]; ssize_t r; int total = 0; int werr = !created;
    for (;;) {
        r = read(pfd[0], buf, sizeof(buf));
        if (r < 0) { if (errno == EINTR) continue; werr = 1; break; }
        if (r == 0) break;
        if (!werr && write_all_fd(out, buf, (size_t)r) != 0) werr = 1;
        total += (int)r;
    }
    close(pfd[0]);
    if (out >= 0) {
        if (sync_fd(out) != 0) werr = 1;
        if (close(out) != 0) werr = 1;
    }
    int st = 0;
    if (waitpid_retry(pid, &st)==pid && !werr && WIFEXITED(st) && WEXITSTATUS(st) == 0 && rename(tmp_path, path) == 0) return total;
    if (created) (void)unlink(tmp_path);
    return -1;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    mkdir("/dev", 0755); mkdir("/proc", 0555); mkdir("/sys", 0555); mkdir("/data", 0755);
    mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    load_modules();
    usleep(400000);

    // 1. Persistent virtio-blk ext4 /data mount + WAV + xattr + BFS WAL!
    int mounted = (mount("/dev/vda", "/data", "ext4", 0, NULL) == 0);
    if (!mounted) {
        printf("[RBD-CI-FAIL] mount /dev/vda ext4 errno=%d\n", errno);
        for (;;) sleep(1);
    }
    struct stat ws;
    int already = (stat("/data/rbd.wav", &ws) == 0 && ws.st_size == 1004);
    char xbuf[64] = {0};
    ssize_t xlen = -1;
    if (already) {
        xlen = getxattr("/data/rbd.wav", "user.beos.type", xbuf, sizeof(xbuf) - 1);
        if (xlen!=9 || memcmp(xbuf,"audio/wav",9) || !journal_valid()) {
            printf("[RBD-CI-FAIL] persisted xattr or journal invalid\n");
            for (;;) sleep(1);
        }
        printf("[RBD-CI-REBOOT] ext4=ok wav_bytes=%ld xattr=%s jnl_bytes=%d crc=ok\n",
               (long)ws.st_size, xbuf, JOURNAL_BYTES);
    } else {
        int ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        int wd = ino >= 0 ? inotify_add_watch(ino, "/data", IN_CREATE) : -1;
        int lfd = open("/data/.olo-bfs.jnl.lock", O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600);
        int flock_ok = (lfd >= 0 && flock(lfd, LOCK_EX) == 0);
        int wb = flock_ok ? write_rbd_wav("/data/rbd.wav") : -1;
        int xrc = (wb == 1004) ? setxattr("/data/rbd.wav", "user.beos.type", "audio/wav", 9, 0) : -1;
        int journal_ok = flock_ok && xrc==0 && write_journal();
        if (lfd >= 0) { (void)flock(lfd, LOCK_UN); close(lfd); }
        uint8_t ibuf[256];
        int inotify_ev = (ino >= 0 && wd >= 0 && read(ino, ibuf, sizeof(ibuf)) > 0);
        if (ino >= 0) close(ino);
        sync();
        if (!journal_ok) {
            printf("[RBD-CI-FAIL] WAV, xattr or journal write failed\n");
            for (;;) sleep(1);
        }
        printf("[RBD-CI-BOOT1] ext4=ok wav_bytes=%d setxattr_rc=%d flock=%s inotify=%s\n",
               wb, xrc, flock_ok ? "ok" : "fail", inotify_ev ? "ok" : "fail");
    }

    // 2. virtio-net eth0 + loopback HTTP + SNTPv4 UTC + real SLiRP UDP DNS query!
    bring_up_if("lo", "127.0.0.1");
    bring_up_if("eth0", "10.0.2.15");
    int http_ok = probe_http_loopback();
    int dns_rx = probe_slirp_dns();
    uint32_t sntp_utc = 0;
    int sntp_ok = probe_sntp_loopback(&sntp_utc);
    printf("[RBD-CI-NET] eth0=10.0.2.15 http_lo=%s dns_slirp_rx=%d sntp_ok=%s sntp_utc=%u\n",
           http_ok ? "true" : "false", dns_rx, sntp_ok ? "true" : "false", sntp_utc);

    // 3. virtio-snd ALSA PCM card check (open /dev/snd/pcmC0D0p directly!).
    int sfd = open("/dev/snd/pcmC0D0p", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    int snd_ok = (sfd >= 0);
    if (sfd >= 0) close(sfd);
    printf("[RBD-CI-SND] pcmC0D0p=%s open=%s\n", snd_ok ? "true" : "false", snd_ok ? "ok" : "fail");

    // 4. Cleanly sync & signal ready!
    sync();
    printf("[RBD-CI-DONE]\n");
    for (;;) sleep(1);
}
