#include "pet_brain.h"

#include <stddef.h>

// ---------- tuning (times in ms, levels on the 0..1000 scale) ----------

#define QUIET_LEVEL        80
#define LISTEN_LEVEL       120
#define LISTEN_HOLD        1500
#define ONSET_LEVEL        250     // a beat or a bang must reach this...
#define ONSET_JUMP         200     // ...and jump this much above the recent average
#define ONSET_GAP          180
#define SURPRISE_LEVEL     550     // a bang this loud...
#define SURPRISE_CALM      220     // ...out of a room calmer than this
#define SURPRISE_TIME      1100
#define GRUMPY_COUNT       3       // surprises within GRUMPY_WINDOW make it grumpy
#define GRUMPY_WINDOW      45000
#define GRUMPY_TIME        5000
#define DANCE_ONSETS       5       // beats within DANCE_WINDOW start the dance
#define DANCE_WINDOW       6000
#define DANCE_MIN_AVG      90
#define DANCE_STOP         3500    // no beat for this long ends it
#define HAPPY_TIME         1800
#define EXCITED_CLICKS     3       // pets within EXCITED_WINDOW (single clicks:
#define EXCITED_WINDOW     4000    // two quick ones are a double click)
#define EXCITED_TIME       2600
#define DROWSY_AFTER       120000  // 2 min of silence
#define SLEEP_AFTER        240000  // 4 min of silence
#define WAKE_LEVEL         400
#define WAKING_TIME        1400

// Eye colours
#define COLOR_NORMAL   0x3fe6ff
#define COLOR_BRIGHT   0x8ff3ff
#define COLOR_SURPRISE 0xc8faff
#define COLOR_GRUMPY   0xff7a3d
#define COLOR_DROWSY   0x2aa4b8
#define COLOR_SLEEP    0x1c6f80

// ---------- small helpers ----------

static uint32_t rnd(pet_brain_t *b)
{
    // xorshift32
    uint32_t x = b->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return b->rng = x;
}

static int rnd_range(pet_brain_t *b, int lo, int hi)
{
    return lo + (int)(rnd(b) % (uint32_t)(hi - lo + 1));
}

static void chirp(pet_brain_t *b, int f0, int f1, int ms)
{
    if (b->chirp) b->chirp(f0, f1, ms);
}

static int count_since(const uint32_t *stamps, int n, uint32_t now, uint32_t window)
{
    int c = 0;
    for (int i = 0; i < n; i++) {
        if (stamps[i] != 0 && now - stamps[i] <= window) c++;
    }
    return c;
}

// Triangle wave in -amp..amp with the given period.
static int tri(uint32_t t, uint32_t period, int amp)
{
    const int p = (int)(t % period);
    const int half = (int)period / 2;
    const int v = p < half ? p : (int)period - p;     // 0..half
    return (v * 4 * amp / (int)period) - amp;
}

static void set_mood(pet_brain_t *b, pet_mood_t mood, uint32_t duration)
{
    b->mood = mood;
    b->mood_since = b->now;
    b->mood_until = duration ? b->now + duration : 0;
}

static bool timed_out(const pet_brain_t *b)
{
    return b->mood_until != 0 && (int32_t)(b->now - b->mood_until) >= 0;
}

// ---------- public ----------

const char *pet_mood_name(pet_mood_t mood)
{
    static const char *names[] = {"idle", "listen", "surprised", "happy", "excited",
                                  "dance", "grumpy", "drowsy", "sleep", "waking"};
    return (unsigned)mood < sizeof(names) / sizeof(names[0]) ? names[mood] : "?";
}

void pet_brain_init(pet_brain_t *b, uint32_t seed, pet_chirp_fn chirp_fn)
{
    *b = (pet_brain_t){0};
    b->rng = seed ? seed : 0x2545f491u;
    b->chirp = chirp_fn;
    b->mood = PET_IDLE;
    b->next_blink = 1500;
    b->next_glance = 800;
}

void pet_brain_click(pet_brain_t *b)
{
    if (b->mood == PET_SLEEP || b->mood == PET_DROWSY) {
        set_mood(b, PET_WAKING, WAKING_TIME);
        b->quiet_ms = 0;
        chirp(b, 500, 1400, 120);
        return;
    }
    b->clicks[b->click_idx++ % EXCITED_CLICKS] = b->now ? b->now : 1;
    if (count_since(b->clicks, EXCITED_CLICKS, b->now, EXCITED_WINDOW) >= EXCITED_CLICKS) {
        set_mood(b, PET_EXCITED, EXCITED_TIME);
        for (int i = 0; i < EXCITED_CLICKS; i++) b->clicks[i] = 0;
        chirp(b, 900, 1500, 70);
        chirp(b, 1200, 1900, 70);
        chirp(b, 1500, 2400, 90);
        b->bounce_v = -10 * 16;
    } else {
        set_mood(b, PET_HAPPY, HAPPY_TIME);
        chirp(b, 900, 1400, 60);
        chirp(b, 1200, 1800, 80);
        b->bounce_v = -5 * 16;
    }
    b->quiet_ms = 0;
}

bool pet_brain_toggle_sleep(pet_brain_t *b)
{
    if (b->mood == PET_SLEEP) {
        set_mood(b, PET_WAKING, WAKING_TIME);
        b->quiet_ms = 0;
        chirp(b, 500, 1400, 120);
        return false;
    }
    set_mood(b, PET_SLEEP, 0);
    chirp(b, 900, 500, 260);
    return true;
}

const pet_pose_t *pet_brain_pose(const pet_brain_t *b)
{
    return &b->pose;
}

void pet_brain_step(pet_brain_t *b, uint32_t now, int level)
{
    uint32_t dt = b->now ? now - b->now : 0;
    if (dt > 200) dt = 200;
    b->now = now;

    // ----- hearing -----
    const int avg = b->avg_x16 / 16;           // average before this sample
    b->avg_x16 += (level * 16 - b->avg_x16) / 25;  // ~1 s at 25 fps

    bool onset = false;
    if (level > ONSET_LEVEL && level - avg > ONSET_JUMP && now - b->last_onset > ONSET_GAP) {
        onset = true;
        b->last_onset = now;
        b->onsets[b->onset_idx++ % 8] = now;
    }
    if (level >= LISTEN_LEVEL) b->last_sound = now;
    b->quiet_ms = level < QUIET_LEVEL ? b->quiet_ms + dt : 0;

    // ----- mood transitions -----
    switch (b->mood) {
    case PET_SLEEP:
        if (level > WAKE_LEVEL) {
            set_mood(b, PET_WAKING, WAKING_TIME);
            b->quiet_ms = 0;
            b->bounce_v = -6 * 16;
            chirp(b, 500, 1400, 120);
        }
        break;

    case PET_DANCE:
        if (onset) b->bounce_v = -7 * 16;
        if (now - b->last_onset > DANCE_STOP) set_mood(b, PET_IDLE, 0);
        break;

    default: {
        const bool calm_mood = b->mood != PET_GRUMPY && b->mood != PET_SURPRISED && b->mood != PET_EXCITED;

        // A bang out of a calm room.
        if (calm_mood && onset && level > SURPRISE_LEVEL && avg < SURPRISE_CALM) {
            b->surprises[b->surprise_idx++ % GRUMPY_COUNT] = now;
            if (count_since(b->surprises, GRUMPY_COUNT, now, GRUMPY_WINDOW) >= GRUMPY_COUNT) {
                for (int i = 0; i < GRUMPY_COUNT; i++) b->surprises[i] = 0;
                set_mood(b, PET_GRUMPY, GRUMPY_TIME);
                chirp(b, 420, 260, 240);
            } else {
                set_mood(b, PET_SURPRISED, SURPRISE_TIME);
                chirp(b, 700, 1900, 90);
            }
            b->bounce_v = -9 * 16;
            break;
        }

        // Steady beats: dance.
        if (calm_mood && count_since(b->onsets, 8, now, DANCE_WINDOW) >= DANCE_ONSETS && avg > DANCE_MIN_AVG) {
            set_mood(b, PET_DANCE, 0);
            chirp(b, 1200, 1600, 50);
            chirp(b, 1600, 1200, 50);
            break;
        }

        if (timed_out(b)) set_mood(b, PET_IDLE, 0);

        if (b->mood == PET_IDLE || b->mood == PET_LISTEN || b->mood == PET_DROWSY) {
            if (b->quiet_ms > SLEEP_AFTER) {
                set_mood(b, PET_SLEEP, 0);
                chirp(b, 900, 500, 260);
            } else if (b->quiet_ms > DROWSY_AFTER) {
                if (b->mood != PET_DROWSY) set_mood(b, PET_DROWSY, 0);
            } else if (level >= LISTEN_LEVEL) {
                if (b->mood != PET_LISTEN) set_mood(b, PET_LISTEN, 0);
            } else if (b->mood != PET_IDLE && now - b->last_sound > LISTEN_HOLD) {
                set_mood(b, PET_IDLE, 0);
            }
        }
        break;
    }
    }

    // ----- idle life: glances and blinks -----
    const bool slow = b->mood == PET_DROWSY;
    if ((int32_t)(now - b->next_glance) >= 0) {
        const int r = rnd_range(b, 0, 99);
        if (r < 15) {                       // a big look to one side
            b->glance_x = (int16_t)(rnd_range(b, 0, 1) ? rnd_range(b, 24, 30) : -rnd_range(b, 24, 30));
            b->glance_y = (int16_t)rnd_range(b, -6, 6);
        } else if (r < 25) {                // back to the centre
            b->glance_x = 0;
            b->glance_y = 0;
        } else {
            b->glance_x = (int16_t)rnd_range(b, -16, 16);
            b->glance_y = (int16_t)rnd_range(b, -10, 10);
        }
        if (rnd_range(b, 0, 99) < 8) {       // now and then, a curious squint
            b->curious_until = now + 2000;
            b->curious_left = rnd_range(b, 0, 1);
        }
        b->next_glance = now + (uint32_t)rnd_range(b, 1200, 4000) * (slow ? 2 : 1);
    }

    if ((int32_t)(now - b->next_blink) >= 0) {
        b->blink_start = now;
        b->blink_count = rnd_range(b, 0, 99) < 20 ? 2 : 1;
        b->next_blink = now + (slow ? (uint32_t)rnd_range(b, 1500, 3500) : (uint32_t)rnd_range(b, 2500, 6000));
    }
    const uint32_t blink_len = slow ? 420 : 160;
    int blink = 0;
    for (int i = 0; i < b->blink_count; i++) {
        const uint32_t start = b->blink_start + i * (blink_len + 60);
        if (now >= start && now < start + blink_len) {
            const uint32_t p = (now - start) * 200 / blink_len;   // 0..200
            blink = (int)(p < 100 ? p : 200 - p);
        }
    }

    // ----- bounce spring -----
    b->bounce_v += -b->bounce_y / 4 - b->bounce_v / 5;
    b->bounce_y += b->bounce_v;
    if (b->bounce_y < -20 * 16) b->bounce_y = -20 * 16;
    if (b->bounce_y > 12 * 16) b->bounce_y = 12 * 16;

    // ----- pose for this mood -----
    pet_pose_t p = {
        .eye_w = 54, .eye_h = 66, .gap = 104,
        .left_scale = 100, .right_scale = 100,
        .color = COLOR_NORMAL,
    };
    bool glances = true;
    const uint32_t t = now - b->mood_since;

    switch (b->mood) {
    case PET_IDLE:
        break;
    case PET_LISTEN:
        p.eye_w = 56;
        p.eye_h = 72;
        p.look_y = -6;
        p.color = COLOR_BRIGHT;
        break;
    case PET_SURPRISED:
        p.eye_w = 66;
        p.eye_h = 84;
        p.look_y = -8;
        p.color = COLOR_SURPRISE;
        glances = false;
        blink = 0;
        break;
    case PET_HAPPY:
        p.lid_bottom = 52;
        p.cheeks = 200;
        p.look_y = -2;
        glances = false;
        break;
    case PET_EXCITED: {
        const int pulse = tri(t, 360, 6) + 6;   // 0..12
        p.eye_w = (int16_t)(58 + pulse);
        p.eye_h = (int16_t)(66 + pulse);
        p.lid_bottom = 48;
        p.cheeks = 255;
        p.color = COLOR_BRIGHT;
        p.look_x = (int16_t)tri(t, 520, 8);
        glances = false;
        blink = 0;
        if (t % 520 < 40 && b->bounce_v > -16) b->bounce_v = -6 * 16;
        break;
    }
    case PET_DANCE:
        p.lid_bottom = 45;
        p.cheeks = 160;
        p.look_x = (int16_t)tri(t, 1200, 12);
        glances = false;
        break;
    case PET_GRUMPY:
        p.eye_w = 60;
        p.eye_h = 50;
        p.lid_top = 42;
        p.look_y = 4;
        p.color = COLOR_GRUMPY;
        glances = false;
        break;
    case PET_DROWSY:
        p.lid_top = 48;
        p.look_y = 6;
        p.color = COLOR_DROWSY;
        break;
    case PET_SLEEP:
        p.look_y = 10;
        p.color = COLOR_SLEEP;
        p.zzz = 1;
        glances = false;
        blink = 92 + tri(now, 4000, 4);          // slow breathing
        break;
    case PET_WAKING:
        p.eye_w = 60;
        p.eye_h = 74;
        p.color = COLOR_BRIGHT;
        if (t < 500) blink = (int)(t < 250 ? 100 - t * 100 / 250 : 0);
        break;
    }

    if (glances) {
        p.look_x += b->glance_x;
        p.look_y += b->glance_y;
        if ((int32_t)(now - b->curious_until) < 0) {
            p.left_scale = b->curious_left ? 116 : 90;
            p.right_scale = b->curious_left ? 90 : 116;
        }
    }
    p.blink = (uint8_t)(blink < 0 ? 0 : blink > 100 ? 100 : blink);
    p.face_y = (int16_t)(b->bounce_y / 16);
    b->pose = p;
}
