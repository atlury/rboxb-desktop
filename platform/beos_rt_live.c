// Pillar 1 live Linux OS proof: BeOS-inspired lock-free multi-thread runtime.
// 1. High-priority input thread (attempts SCHED_FIFO, graceful fallback) -> lock-free SPSC ring
// 2. Real-time audio clock thread paced by Linux timerfd (5ms / 240-sample period @ 48 kHz)
// 3. Two independent per-window client threads: Win A stalls 80ms while Win B commits freely!
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#define RING_CAP 64
#define RING_MASK (RING_CAP - 1)

// Minimal Linux SCHED_DEADLINE (EDF+CBS, Abeni & Buttazzo 1998) ABI struct.
struct rbd_sched_attr {
    uint32_t size;
    uint32_t sched_policy;
    uint64_t sched_flags;
    int32_t  sched_nice;
    uint32_t sched_priority;
    uint64_t sched_runtime;
    uint64_t sched_deadline;
    uint64_t sched_period;
};
#define RBD_SCHED_DEADLINE 6U

// Cache-line-isolated SPSC ring indices + cached shadow indices (Lê et al., PPoPP 2013)
// — eliminates false sharing across producer & consumer cores!
struct input_ev { uint32_t code; uint64_t ts_ns; };
static struct input_ev g_ring[RING_CAP];
_Alignas(64) static _Atomic size_t g_head = 0;
_Alignas(64) static size_t g_tail_cached = 0;
_Alignas(64) static _Atomic size_t g_tail = 0;
_Alignas(64) static size_t g_head_cached = 0;
static pthread_barrier_t start;
static int input_policy;
static unsigned audio_callbacks, input_during_stall, late_periods;
static _Atomic int g_win_a_stalled = 0;
static _Atomic uint64_t g_win_b_commits = 0;
static _Atomic uint64_t g_audio_periods = 0;
static _Atomic uint64_t g_input_sent = 0;
static _Atomic uint64_t g_input_recv = 0;

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void *input_thread(void *arg) {
    (void)arg;
    // Prefer SCHED_DEADLINE (EDF+CBS bounds CPU share), fallback to SCHED_FIFO (best-effort unprivileged).
#ifdef SYS_sched_setattr
    struct rbd_sched_attr sa = {
        .size = sizeof(sa),
        .sched_policy = RBD_SCHED_DEADLINE,
        .sched_runtime = 500000ULL,   // 0.5 ms budget
        .sched_deadline = 2000000ULL, // 2.0 ms deadline
        .sched_period = 5000000ULL,   // 5.0 ms period
    };
    if (syscall(SYS_sched_setattr, 0, &sa, 0U) != 0) {
        struct sched_param sp = { .sched_priority = 20 };
        (void)pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    }
#else
    struct sched_param sp = { .sched_priority = 20 };
    (void)pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
#endif
    input_policy = sched_getscheduler(0);
    pthread_barrier_wait(&start);
    for (uint32_t i = 0; i < 32; i++) {
        size_t h = atomic_load_explicit(&g_head, memory_order_relaxed);
        if (h - g_tail_cached >= RING_CAP) {
            g_tail_cached = atomic_load_explicit(&g_tail, memory_order_acquire);
        }
        if (h - g_tail_cached < RING_CAP) {
            g_ring[h & RING_MASK].code = i + 1;
            g_ring[h & RING_MASK].ts_ns = now_ns();
            atomic_store_explicit(&g_head, h + 1, memory_order_release);
            atomic_fetch_add_explicit(&g_input_sent, 1, memory_order_relaxed);
        }
        usleep(2000); // push events right through Win A's 80ms stall!
    }
    return NULL;
}

static void *audio_thread(void *arg) {
    (void)arg;
    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
    pthread_barrier_wait(&start);
    if (tfd < 0) return (void *)1;
    struct itimerspec its = {
        .it_value = { .tv_sec = 0, .tv_nsec = 5000000 },
        .it_interval = { .tv_sec = 0, .tv_nsec = 5000000 }, // exact 5ms (240 frames @ 48 kHz)
    };
    if (timerfd_settime(tfd, 0, &its, NULL) != 0) { close(tfd); return (void *)1; }
    while (atomic_load(&g_audio_periods) < 16) {
        uint64_t exp = 0;
        ssize_t r;
        do { r = read(tfd, &exp, sizeof(exp)); } while (r < 0 && errno == EINTR);
        if (r != sizeof(exp)) { close(tfd); return (void *)1; }
        if (atomic_load(&g_win_a_stalled)) ++audio_callbacks;
        late_periods += exp - 1;
        atomic_fetch_add(&g_audio_periods, exp);
    }
    close(tfd);
    return NULL;
}

static void *win_a_stalled_thread(void *arg) {
    (void)arg;
    atomic_store_explicit(&g_win_a_stalled, 1, memory_order_release);
    pthread_barrier_wait(&start);
    usleep(80000); // simulate 80ms hung/stalled client renderer (ZERO global lock held!)
    atomic_store_explicit(&g_win_a_stalled, 0, memory_order_release);
    return NULL;
}

static void *win_b_fast_thread(void *arg) {
    (void)arg;
    // Per-window ownership: commits freely & drains input ring while Win A is stalled!
    pthread_barrier_wait(&start);
    for (int i = 0; i < 500 && atomic_load(&g_input_recv) < 32; i++) {
        size_t t = atomic_load_explicit(&g_tail, memory_order_relaxed);
        if (t >= g_head_cached) {
            g_head_cached = atomic_load_explicit(&g_head, memory_order_acquire);
        }
        while (t < g_head_cached) {
            if (g_ring[t & RING_MASK].code != t + 1) return (void *)1;
            if (atomic_load(&g_win_a_stalled)) ++input_during_stall;
            atomic_fetch_add_explicit(&g_input_recv, 1, memory_order_relaxed);
            t++;
            atomic_store_explicit(&g_tail, t, memory_order_release);
        }
        if (atomic_load_explicit(&g_win_a_stalled, memory_order_acquire)) {
            atomic_fetch_add_explicit(&g_win_b_commits, 1, memory_order_relaxed);
        }
        usleep(2000);
    }
    return NULL;
}

int main(void) {
    pthread_t ti, ta, twa, twb;
    void *ares = NULL;
    if (pthread_barrier_init(&start, NULL, 4)) return 6;
    if (pthread_create(&ta, NULL, audio_thread, NULL) != 0) return 1;
    if (pthread_create(&twa, NULL, win_a_stalled_thread, NULL) != 0) return 2;
    if (pthread_create(&ti, NULL, input_thread, NULL) != 0) return 3;
    if (pthread_create(&twb, NULL, win_b_fast_thread, NULL) != 0) return 4;

    pthread_join(twa, NULL);
    pthread_join(ti, NULL);
    pthread_join(twb, NULL);
    pthread_join(ta, &ares);
    pthread_barrier_destroy(&start);

    uint64_t bc = atomic_load(&g_win_b_commits);
    uint64_t ap = atomic_load(&g_audio_periods);
    uint64_t is = atomic_load(&g_input_sent);
    uint64_t ir = atomic_load(&g_input_recv);
    if (ares != NULL || bc == 0 || audio_callbacks == 0 || input_during_stall == 0 || is != 32 || ir != is) {
        fprintf(stderr, "BEOS_RT FAIL bc=%llu ap=%llu in=%llu/%llu\n",
                (unsigned long long)bc, (unsigned long long)ap,
                (unsigned long long)ir, (unsigned long long)is);
        return 5;
    }
    printf("BEOS_RT LIVE OK: during_stall commits=%llu timer_reads=%u inputs=%u total_periods=%llu late=%u received=%llu/32 policy=%d\n",
           (unsigned long long)bc, audio_callbacks, input_during_stall, (unsigned long long)ap,
           late_periods, (unsigned long long)ir, input_policy);
    return 0;
}
