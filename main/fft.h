// Small fixed-point radix-2 FFT. The ESP32-C3 has no FPU, so everything
// here is integer math; floats are only used once to build the tables.
#pragma once

#include <stdint.h>

#define FFT_LOG2N 8
#define FFT_N     (1 << FFT_LOG2N)   // 256 points: 62.5 Hz per bin at 16 kHz

// Build the twiddle and Hann window tables. Call once.
void fft_init(void);

// Window `samples` (FFT_N values), transform, and write FFT_N/2 power values
// (re^2 + im^2 of each bin, bins 0..FFT_N/2-1) into `power`.
void fft_power_spectrum(const int16_t *samples, uint32_t *power);
