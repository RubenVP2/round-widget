#include "hearing.h"

#include <math.h>
#include <stddef.h>

// ---------- tuning (times in ms, levels on the 0..1000 scale) ----------

#define ONSET_LEVEL     250     // a beat or a bang must reach this...
#define ONSET_JUMP      200     // ...and jump this much above the recent average
#define ONSET_GAP       180
#define KNOCK_BANDS     12      // bands lit at once to call an onset broadband
#define KNOCK_BAND_MIN  250
#define KNOCK_HOLD      450
#define QUIET           70
#define TONAL_MIN       550     // share of the power in one peak for a whistle
#define WHISTLE_LEVEL   150
#define WHISTLE_LO_HZ   400
#define WHISTLE_HI_HZ   4500
#define PITCH_LO_HZ     600     // pitch 0..1000 spans this range, log scale
#define PITCH_HI_HZ     3000
#define BEAT_WINDOW     4200
#define BEAT_MIN        5
#define VOICE_MOD_PCT   32      // level spread / mean, voice is bumpy
#define VOICE_CENT_LO   120
#define VOICE_CENT_HI   620
#define GLOW_FROM       60
#define GLOW_RANGE      480

static uint32_t rnd(hearing_t *h)
{
    uint32_t x = h->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return h->rng = x;
}

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

const char *hear_kind_name(hear_kind_t kind)
{
    static const char *names[] = {"silence", "voice", "music", "whistle", "knock", "noise"};
    return (unsigned)kind < sizeof(names) / sizeof(names[0]) ? names[kind] : "?";
}

uint32_t hear_kind_color(hear_kind_t kind)
{
    static const uint32_t colors[] = {
        [HEAR_SILENCE] = 0xffe7bd,  // the eyes' cream
        [HEAR_VOICE] = 0xffe2b8,    // warm white
        [HEAR_MUSIC] = 0xff5fa2,    // pink
        [HEAR_WHISTLE] = 0xffd23f,  // gold
        [HEAR_KNOCK] = 0xffffff,
        [HEAR_NOISE] = 0x5d7a8c,    // grey blue
    };
    return (unsigned)kind < sizeof(colors) / sizeof(colors[0]) ? colors[kind] : colors[0];
}

void hearing_config_defaults(hear_config_t *cfg)
{
    if (!cfg) return;
    *cfg = (hear_config_t){
        .quiet = QUIET,
        .onset_level = ONSET_LEVEL,
        .onset_jump = ONSET_JUMP,
        .onset_gap_ms = ONSET_GAP,
        .knock_bands = KNOCK_BANDS,
        .knock_band_min = KNOCK_BAND_MIN,
        .whistle_tonal = TONAL_MIN,
        .whistle_level = WHISTLE_LEVEL,
        .whistle_lo_hz = WHISTLE_LO_HZ,
        .whistle_hi_hz = WHISTLE_HI_HZ,
        .voice_mod_pct = VOICE_MOD_PCT,
        .voice_cent_lo = VOICE_CENT_LO,
        .voice_cent_hi = VOICE_CENT_HI,
        .beat_window_ms = BEAT_WINDOW,
        .beat_min = BEAT_MIN,
    };
}

void hearing_set_config(hearing_t *h, const hear_config_t *cfg)
{
    if (!h || !cfg) return;
    hear_config_t c = *cfg;
    c.quiet = (uint16_t)clampi(c.quiet, 0, 1000);
    c.onset_level = (uint16_t)clampi(c.onset_level, 0, 1000);
    c.onset_jump = (uint16_t)clampi(c.onset_jump, 0, 1000);
    c.onset_gap_ms = (uint16_t)clampi(c.onset_gap_ms, 50, 2000);
    c.knock_bands = (uint16_t)clampi(c.knock_bands, 1, HEAR_BANDS);
    c.knock_band_min = (uint16_t)clampi(c.knock_band_min, 0, 1000);
    c.whistle_tonal = (uint16_t)clampi(c.whistle_tonal, 100, 1000);
    c.whistle_level = (uint16_t)clampi(c.whistle_level, 0, 1000);
    c.whistle_lo_hz = (uint16_t)clampi(c.whistle_lo_hz, 100, 6000);
    c.whistle_hi_hz = (uint16_t)clampi(c.whistle_hi_hz, 200, 7500);
    if (c.whistle_hi_hz < c.whistle_lo_hz + 100) {
        c.whistle_hi_hz = (uint16_t)clampi(c.whistle_lo_hz + 100, 200, 7500);
        if (c.whistle_lo_hz > c.whistle_hi_hz - 100) {
            c.whistle_lo_hz = (uint16_t)(c.whistle_hi_hz - 100);
        }
    }
    c.voice_mod_pct = (uint16_t)clampi(c.voice_mod_pct, 5, 200);
    c.voice_cent_lo = (uint16_t)clampi(c.voice_cent_lo, 0, 1000);
    c.voice_cent_hi = (uint16_t)clampi(c.voice_cent_hi, 0, 1000);
    if (c.voice_cent_hi < c.voice_cent_lo + 20) {
        c.voice_cent_hi = (uint16_t)clampi(c.voice_cent_lo + 20, 20, 1000);
        if (c.voice_cent_lo > c.voice_cent_hi - 20) {
            c.voice_cent_lo = (uint16_t)(c.voice_cent_hi - 20);
        }
    }
    c.beat_window_ms = (uint16_t)clampi(c.beat_window_ms, 1000, 10000);
    c.beat_min = (uint16_t)clampi(c.beat_min, 2, 8);
    h->cfg = c;
}

void hearing_get_config(const hearing_t *h, hear_config_t *out)
{
    if (!h || !out) return;
    *out = h->cfg;
}

void hearing_init(hearing_t *h, uint32_t seed)
{
    *h = (hearing_t){0};
    hearing_config_defaults(&h->cfg);
    h->rng = seed ? seed : 0x9e3779b9u;
    h->side = 1;
    h->angle = 180;
    h->angle_x16 = 180 * 16;
    h->centroid = 500;
    h->pitch = 500;
}

void hearing_set_direction(hearing_t *h, bool known, int azimuth_deg)
{
    h->has_direction = known;
    h->direction = clampi(azimuth_deg, -90, 90);
}

// Onsets of the last BEAT_WINDOW ms, oldest first; true if evenly spaced.
static bool regular_beats(const hearing_t *h)
{
    uint32_t t[8];
    int n = 0;
    for (int i = 0; i < 8; i++) {
        const uint32_t s = h->onsets[(h->onset_idx + i) % 8];   // oldest first
        if (s != 0 && h->now - s <= h->cfg.beat_window_ms) t[n++] = s;
    }
    if (n < h->cfg.beat_min) return false;
    int64_t sum = 0;
    for (int i = 1; i < n; i++) sum += t[i] - t[i - 1];
    const int64_t mean = sum / (n - 1);
    int64_t var = 0;
    for (int i = 1; i < n; i++) {
        const int64_t d = (int64_t)(t[i] - t[i - 1]) - mean;
        var += d * d;
    }
    var /= (n - 1);
    return var * 100 < 9 * mean * mean;   // spread under 30 % of the beat
}

void hearing_step(hearing_t *h, uint32_t now, const hear_input_t *in)
{
    const hear_config_t *cfg = &h->cfg;
    h->now = now;
    h->prev_level = h->level;
    const int level = in->level;
    h->level = level;

    // ----- onsets, like a drum hit or a door -----
    h->avg = h->avg_x16 / 16;
    h->avg_x16 += (level * 16 - h->avg_x16) / 25;   // ~1 s at 25 fps
    h->onset = false;
    h->knock = false;
    if (level > cfg->onset_level && level - h->avg > cfg->onset_jump && now - h->last_onset > cfg->onset_gap_ms) {
        h->onset = true;
        h->last_onset = now;
        h->onsets[h->onset_idx++ % 8] = now;
        h->onset_idx %= 8;
        int lit = 0;
        for (int b = 0; b < HEAR_BANDS; b++) lit += in->bands[b] >= cfg->knock_band_min;
        if (lit >= cfg->knock_bands) {
            h->knock = true;
            h->knock_until = now + KNOCK_HOLD;
        }
        if (!h->has_direction) h->side = (rnd(h) & 1) ? 1 : -1;
    }

    // ----- spectral centroid: where the energy sits, lows to highs -----
    int32_t sum = 0, weighted = 0;
    for (int b = 0; b < HEAR_BANDS; b++) {
        sum += in->bands[b];
        weighted += in->bands[b] * b;
    }
    if (sum > 200) {
        const int c = (int)((int64_t)weighted * HEAR_MAX / ((int64_t)sum * (HEAR_BANDS - 1)));
        h->centroid += (c - h->centroid) * 3 / 10;
    }

    // ----- level history: voice is bumpy, noise is flat -----
    h->hist[h->hist_idx] = (int16_t)level;
    h->hist_idx = (uint8_t)((h->hist_idx + 1) % 40);
    if (h->hist_n < 40) h->hist_n++;
    int64_t hs = 0;
    for (int i = 0; i < h->hist_n; i++) hs += h->hist[i];
    const int64_t mean = hs / h->hist_n;
    int64_t var = 0;
    for (int i = 0; i < h->hist_n; i++) var += (h->hist[i] - mean) * (h->hist[i] - mean);
    var /= h->hist_n;
    const bool bumpy = var * 10000 > (int64_t)cfg->voice_mod_pct * cfg->voice_mod_pct * (mean + 1) * (mean + 1);

    // ----- the kind of sound -----
    const bool tonal = in->tonal >= cfg->whistle_tonal && level > cfg->whistle_level &&
                       in->pitch_hz >= cfg->whistle_lo_hz && in->pitch_hz <= cfg->whistle_hi_hz;
    if (level < cfg->quiet && mean < cfg->quiet) h->kind = HEAR_SILENCE;
    else if (tonal) h->kind = HEAR_WHISTLE;
    else if (regular_beats(h)) h->kind = HEAR_MUSIC;
    else if ((int32_t)(h->knock_until - now) > 0) h->kind = HEAR_KNOCK;
    else if (bumpy && h->centroid > cfg->voice_cent_lo && h->centroid < cfg->voice_cent_hi && mean > cfg->quiet) h->kind = HEAR_VOICE;
    else if (mean > cfg->quiet) h->kind = HEAR_NOISE;
    else h->kind = HEAR_SILENCE;

    if (tonal) {
        const float r = logf((float)in->pitch_hz / PITCH_LO_HZ) / logf((float)PITCH_HI_HZ / PITCH_LO_HZ);
        const int p = clampi((int)(r * HEAR_MAX), 0, HEAR_MAX);
        h->pitch += (p - h->pitch) / 2;
    }

    // ----- the glow: an angle and a strength -----
    // Spectral angle: lows at the bottom (180), highs near the top (20), on a
    // side picked at each new sound. A real direction puts it on the lower half,
    // left or right of the viewer.
    int target;
    if (h->has_direction) {
        target = 180 - h->direction;
    } else {
        const int v = 180 - h->centroid * 160 / HEAR_MAX;
        target = h->side > 0 ? v : 360 - v;
    }
    int diff = (target * 16 - h->angle_x16) % (360 * 16);
    if (diff > 180 * 16) diff -= 360 * 16;
    if (diff < -180 * 16) diff += 360 * 16;
    h->angle_x16 = (h->angle_x16 + diff * 18 / 100 + 360 * 16) % (360 * 16);
    h->angle = h->angle_x16 / 16;

    const int g = clampi((level - GLOW_FROM) * HEAR_MAX / GLOW_RANGE, 0, HEAR_MAX);
    int step = (g - h->glow) * (g > h->glow ? 40 : 7) / 100;
    if (step == 0 && g != h->glow) step = g > h->glow ? 1 : -1;
    h->glow += step;
}
