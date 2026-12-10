#include "fft.h"

#include <math.h>

// Q15 tables: cos/sin for the twiddles, Hann window.
static int16_t s_cos[FFT_N / 2];
static int16_t s_sin[FFT_N / 2];
static int16_t s_window[FFT_N];
static uint8_t s_bitrev[FFT_N];

static int32_t s_re[FFT_N];
static int32_t s_im[FFT_N];

void fft_init(void)
{
    for (int i = 0; i < FFT_N / 2; i++) {
        const float a = 2.0f * (float)M_PI * i / FFT_N;
        s_cos[i] = (int16_t)lrintf(cosf(a) * 32767.0f);
        s_sin[i] = (int16_t)lrintf(sinf(a) * 32767.0f);
    }
    for (int i = 0; i < FFT_N; i++) {
        s_window[i] = (int16_t)lrintf((0.5f - 0.5f * cosf(2.0f * (float)M_PI * i / (FFT_N - 1))) * 32767.0f);
        int r = 0;
        for (int b = 0; b < FFT_LOG2N; b++) {
            if (i & (1 << b)) r |= 1 << (FFT_LOG2N - 1 - b);
        }
        s_bitrev[i] = (uint8_t)r;
    }
}

void fft_power_spectrum(const int16_t *samples, uint32_t *power)
{
    // Window and load in bit-reversed order.
    for (int i = 0; i < FFT_N; i++) {
        const int j = s_bitrev[i];
        s_re[j] = ((int32_t)samples[i] * s_window[i]) >> 15;
        s_im[j] = 0;
    }

    // Iterative butterflies. Each stage halves the values so nothing overflows:
    // the result is the true spectrum divided by FFT_N.
    for (int size = 2; size <= FFT_N; size <<= 1) {
        const int half = size >> 1;
        const int step = FFT_N / size;
        for (int start = 0; start < FFT_N; start += size) {
            for (int k = 0; k < half; k++) {
                const int32_t wr = s_cos[k * step];
                const int32_t wi = -s_sin[k * step];
                const int a = start + k;
                const int b = a + half;
                const int32_t tr = (int32_t)(((int64_t)s_re[b] * wr - (int64_t)s_im[b] * wi) >> 15);
                const int32_t ti = (int32_t)(((int64_t)s_re[b] * wi + (int64_t)s_im[b] * wr) >> 15);
                s_re[b] = (s_re[a] - tr) >> 1;
                s_im[b] = (s_im[a] - ti) >> 1;
                s_re[a] = (s_re[a] + tr) >> 1;
                s_im[a] = (s_im[a] + ti) >> 1;
            }
        }
    }

    for (int i = 0; i < FFT_N / 2; i++) {
        const int64_t p = (int64_t)s_re[i] * s_re[i] + (int64_t)s_im[i] * s_im[i];
        power[i] = p > UINT32_MAX ? UINT32_MAX : (uint32_t)p;
    }
}
