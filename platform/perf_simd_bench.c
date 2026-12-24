// Pillar 6 live Linux x86_64 SIMD throughput benchmark & bit-exact check.
// Compares scalar RGBA8 -> XRGB8888 conversion against branchless 64-bit SWAR (and AVX2 if available!).
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#if defined(__x86_64__)
#include <immintrin.h>
#endif

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void conv_scalar(const uint32_t *src, uint32_t *dst, size_t n) {
    for (size_t i = 0; i < n; i++) {
        uint32_t w = src[i];
        uint32_t r = w & 0xffU, g = (w >> 8) & 0xffU, b = (w >> 16) & 0xffU;
        dst[i] = 0xff000000U | (r << 16) | (g << 8) | b;
    }
}

static void conv_swar64(const uint32_t *src, uint32_t *dst, size_t n) {
    const uint64_t *s = (const uint64_t *)src;
    uint64_t *d = (uint64_t *)dst;
    size_t pairs = n / 2;
    for (size_t i = 0; i < pairs; i++) {
        uint64_t w = s[i];
        uint64_t r = (w & 0x000000ff000000ffULL) << 16;
        uint64_t g =  w & 0x0000ff000000ff00ULL;
        uint64_t b = (w & 0x00ff000000ff0000ULL) >> 16;
        d[i] = r | g | b | 0xff000000ff000000ULL;
    }
    if (n & 1) conv_scalar(src + n - 1, dst + n - 1, 1);
}

#if defined(__x86_64__)
__attribute__((target("avx2")))
static void conv_avx2(const uint32_t *src, uint32_t *dst, size_t n) {
    const __m256i shuf = _mm256_setr_epi8(
        2,1,0,-1, 6,5,4,-1, 10,9,8,-1, 14,13,12,-1,
        2,1,0,-1, 6,5,4,-1, 10,9,8,-1, 14,13,12,-1);
    const __m256i alpha = _mm256_set1_epi32((int)0xff000000U);
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256i v = _mm256_loadu_si256((const __m256i *)(src + i));
        v = _mm256_or_si256(_mm256_shuffle_epi8(v, shuf), alpha);
        _mm256_storeu_si256((__m256i *)(dst + i), v);
    }
    conv_swar64(src + i, dst + i, n - i);
}

// Non-temporal streaming stores bypass RFO cache-line read-allocate (Roofline model, Williams et al. 2009).
__attribute__((target("avx2")))
static void conv_avx2_nt(const uint32_t *src, uint32_t *dst, size_t n) {
    const __m256i shuf = _mm256_setr_epi8(
        2,1,0,-1, 6,5,4,-1, 10,9,8,-1, 14,13,12,-1,
        2,1,0,-1, 6,5,4,-1, 10,9,8,-1, 14,13,12,-1);
    const __m256i alpha = _mm256_set1_epi32((int)0xff000000U);
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256i v = _mm256_load_si256((const __m256i *)(src + i));
        v = _mm256_or_si256(_mm256_shuffle_epi8(v, shuf), alpha);
        _mm256_stream_si256((__m256i *)(dst + i), v);
    }
    _mm_sfence();
    conv_swar64(src + i, dst + i, n - i);
}
#endif

int main(void) {
    const size_t N = 1280 * 800; // 1.024 Mpx frame
    uint32_t *src = aligned_alloc(32, N * 4);
    uint32_t *a = aligned_alloc(32, N * 4);
    uint32_t *b = aligned_alloc(32, N * 4);
    if (!src || !a || !b) return 1;
    for (size_t i = 0; i < N; i++) src[i] = (uint32_t)(i * 2654435761u);

    uint64_t t0 = now_ns();
    for (int it = 0; it < 20; it++) conv_scalar(src, a, N);
    uint64_t t1 = now_ns();
    for (int it = 0; it < 20; it++) conv_swar64(src, b, N);
    uint64_t t2 = now_ns();

    for (size_t i = 0; i < N; i++) {
        if (a[i] != b[i]) { fprintf(stderr, "SWAR mismatch at %zu\n", i); return 2; }
    }
    double sc_mpx = (20.0 * N) / ((double)(t1 - t0) / 1e9) / 1e6;
    double sw_mpx = (20.0 * N) / ((double)(t2 - t1) / 1e9) / 1e6;

    const char *avx_msg = "n/a";
    const char *nt_msg = "n/a";
    char avx_buf[64], nt_buf[64];
#if defined(__x86_64__)
    if (__builtin_cpu_supports("avx2")) {
        uint64_t t3 = now_ns();
        for (int it = 0; it < 20; it++) conv_avx2(src, b, N);
        uint64_t t4 = now_ns();
        for (size_t i = 0; i < N; i++) {
            if (a[i] != b[i]) { fprintf(stderr, "AVX2 mismatch at %zu\n", i); return 3; }
        }
        double av_mpx = (20.0 * N) / ((double)(t4 - t3) / 1e9) / 1e6;
        snprintf(avx_buf, sizeof(avx_buf), "%.0fMpx/s(exact)", av_mpx);
        avx_msg = avx_buf;

        uint64_t t5 = now_ns();
        for (int it = 0; it < 20; it++) conv_avx2_nt(src, b, N);
        uint64_t t6 = now_ns();
        for (size_t i = 0; i < N; i++) {
            if (a[i] != b[i]) { fprintf(stderr, "AVX2-NT mismatch at %zu\n", i); return 4; }
        }
        double nt_mpx = (20.0 * N) / ((double)(t6 - t5) / 1e9) / 1e6;
        snprintf(nt_buf, sizeof(nt_buf), "%.0fMpx/s(exact)", nt_mpx);
        nt_msg = nt_buf;
    }
#endif
    printf("PERF SIMD OK: scalar=%.0fMpx/s swar64=%.0fMpx/s(exact) avx2=%s avx2_nt=%s\n", sc_mpx, sw_mpx, avx_msg, nt_msg);
    free(src); free(a); free(b);
    return 0;
}
