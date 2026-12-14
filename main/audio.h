#pragma once

#include <stdbool.h>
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

// Everything the microphone analysis knows about the last block.
typedef struct {
    int level;                     // 0..AUDIO_MAX
    uint16_t bands[AUDIO_BANDS];   // 0..AUDIO_MAX
    int tonal;                     // 0..1000: share of the 440 Hz-4.5 kHz power in its strongest peak
    int pitch_hz;                  // frequency of that peak (a whistle, a sung note)
} audio_frame_t;

void audio_get_frame(audio_frame_t *out);

// Queue a tone whose pitch slides from freq_start to freq_end.
// Non blocking; safe from any task.
void audio_chirp(int freq_start_hz, int freq_end_hz, int duration_ms);

// Queue a plain tone.
void audio_beep(int freq_hz, int duration_ms);

// Queue a tone that slides with a slight warble (a yawn).
void audio_vibrato(int freq_start_hz, int freq_end_hz, int duration_ms);

// Queue a burst of band-passed noise around center_hz (a sneeze).
void audio_noise(int center_hz, int duration_ms);

// Queue silence, to space out the sounds of a sequence.
void audio_rest(int duration_ms);

// Start or stop a continuous purr. The microphone is ignored while it plays.
void audio_purr(bool on);

// Little rising chime, played at boot.
void audio_chime(void);
