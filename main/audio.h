#pragma once

#include <stdint.h>
#include "esp_err.h"

#define AUDIO_SAMPLE_RATE 16000
#define AUDIO_BANDS       24     // spectrum bands, low to high frequency
#define AUDIO_MAX         1000   // full scale for level and bands

// Start the ES8311 codec, the microphone analysis task and the beeper.
esp_err_t audio_init(void);

// Loudness of the room, 0..AUDIO_MAX, auto-adapted to the background noise.
int audio_get_level(void);

// Spectrum, AUDIO_BANDS values 0..AUDIO_MAX.
void audio_get_bands(uint16_t out[AUDIO_BANDS]);

// Queue a tone whose pitch slides from freq_start to freq_end.
// Non blocking; safe from any task.
void audio_chirp(int freq_start_hz, int freq_end_hz, int duration_ms);

// Queue a plain tone.
void audio_beep(int freq_hz, int duration_ms);

// Little rising chime, played at boot.
void audio_chime(void);
