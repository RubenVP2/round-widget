#include "pet_brain.h"

#include <math.h>
#include <stddef.h>

// ---------- tuning (times in ms, levels on the 0..1000 scale) ----------

#define QUIET_LEVEL        80
#define LISTEN_LEVEL       120
#define LISTEN_HOLD        1500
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

#define CLAP_GAP_MIN       150     // two knocks this far apart are a double clap
#define CLAP_GAP_MAX       650
#define WINK_TIME          520
#define CLOCK_DELAY        700     // the time shows this long after the wink...
#define CLOCK_IN           250
#define CLOCK_TIME         3900    // ...for this long, fades included
#define WHISTLE_END        420     // a whistle is over after this much silence
#define WHISTLE_MIN        700     // shorter ones get no answer
#define ECHO_NOTES         10
#define ECHO_NOTE_MS       70
#define SNEEZE_TIME        1700
#define SNEEZE_MIN_GAP     (8 * 60 * 1000)   // a sneeze now and then, when calm
#define SNEEZE_MAX_GAP     (20 * 60 * 1000)
#define YAWN_TIME          2200
#define BEDTIME            (22 * 60)         // minute of the day
#define NIGHT_END          (6 * 60)
#define LED_FLASH_TIME     130

// Eye colours
#define COLOR_NORMAL   0x3fe6ff
#define COLOR_BRIGHT   0x8ff3ff
#define COLOR_SURPRISE 0xc8faff
#define COLOR_GRUMPY   0xff7a3d
#define COLOR_DROWSY   0x2aa4b8
#define COLOR_SLEEP    0x1c6f80
#define COLOR_COLD     0xa8dcff
#define COLOR_HOT      0xffd9a0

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

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static int maxi(int a, int b)
{
    return a > b ? a : b;
}

// a + (b - a) * pct / 100, per channel
static uint32_t mix(uint32_t a, uint32_t b, int pct)
{
    uint32_t out = 0;
    for (int s = 0; s <= 16; s += 8) {
        const int ca = (int)((a >> s) & 0xff), cb = (int)((b >> s) & 0xff);
        out |= (uint32_t)(ca + (cb - ca) * pct / 100) << s;
    }
    return out;
}

static bool before(uint32_t now, uint32_t t)
{
    return (int32_t)(now - t) < 0;
}

static void chirp(pet_brain_t *b, int f0, int f1, int ms)
{
    if (b->voice.chirp) b->voice.chirp(f0, f1, ms);
}

static void rest(pet_brain_t *b, int ms)
{
    if (b->voice.rest) b->voice.rest(ms);
}

static void purr(pet_brain_t *b, bool on)
{
    if (b->voice.purr) b->voice.purr(on);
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

static bool asleep(const pet_brain_t *b)
{
    return b->mood == PET_SLEEP;
}

// ---------- sounds ----------

static void say_wake(pet_brain_t *b) { chirp(b, 500, 1400, 120); }
static void say_sleep(pet_brain_t *b) { chirp(b, 900, 500, 260); }

static void say_pet(pet_brain_t *b)
{
    chirp(b, 900, 1400, 60);
    chirp(b, 1200, 1800, 80);
}

static void say_sneeze(pet_brain_t *b)
{
    // "ah... ah... tchoo", the noise lands with the shake (~850 ms)
    chirp(b, 420, 560, 200);
    rest(b, 230);
    chirp(b, 460, 680, 260);
    rest(b, 140);
    if (b->voice.noise) b->voice.noise(2600, 150);
}

static void say_yawn(pet_brain_t *b)
{
    if (b->voice.vibrato) b->voice.vibrato(720, 330, 780);
}

// ---------- public ----------

const char *pet_mood_name(pet_mood_t mood)
{
    static const char *names[] = {"idle", "listen", "surprised", "happy", "excited",
                                  "dance", "grumpy", "drowsy", "sleep", "waking"};
    return (unsigned)mood < sizeof(names) / sizeof(names[0]) ? names[mood] : "?";
}

const char *pet_act_name(pet_act_t act)
{
    static const char *names[] = {"-", "whistle", "echo", "purr", "sneeze", "yawn", "wink", "clock"};
    return (unsigned)act < sizeof(names) / sizeof(names[0]) ? names[act] : "?";
}

void pet_brain_init(pet_brain_t *b, uint32_t seed, const pet_voice_t *voice)
{
    *b = (pet_brain_t){0};
    b->rng = seed ? seed : 0x2545f491u;
    if (voice) b->voice = *voice;
    b->mood = PET_IDLE;
    b->next_blink = 1500;
    b->next_glance = 800;
    b->dance_side = 1;
    b->yawn_slot = -1;
    b->dance_onsets = DANCE_ONSETS;
    b->dance_window_ms = DANCE_WINDOW;
    b->dance_min_avg = DANCE_MIN_AVG;
}

void pet_brain_click(pet_brain_t *b)
{
    if (b->mood == PET_SLEEP || b->mood == PET_DROWSY) {
        set_mood(b, PET_WAKING, WAKING_TIME);
        b->quiet_ms = 0;
        say_wake(b);
        return;
    }
    b->clicks[b->click_idx] = b->now ? b->now : 1;
    b->click_idx = (uint8_t)((b->click_idx + 1) % EXCITED_CLICKS);
    if (count_since(b->clicks, EXCITED_CLICKS, b->now, EXCITED_WINDOW) >= EXCITED_CLICKS) {
        set_mood(b, PET_EXCITED, EXCITED_TIME);
        for (int i = 0; i < EXCITED_CLICKS; i++) b->clicks[i] = 0;
        chirp(b, 900, 1500, 70);
        chirp(b, 1200, 1900, 70);
        chirp(b, 1500, 2400, 90);
        b->bounce_v = -10 * 16;
    } else {
        set_mood(b, PET_HAPPY, HAPPY_TIME);
        say_pet(b);
        b->bounce_v = -5 * 16;
    }
    b->quiet_ms = 0;
}

void pet_brain_hold_start(pet_brain_t *b)
{
    b->holding = true;
    b->hold_since = b->now;
    b->quiet_ms = 0;
    if (asleep(b)) return;   // held while asleep: only the gauge, to wake it
    if (b->mood == PET_DROWSY) set_mood(b, PET_IDLE, 0);
    b->purring = true;
    purr(b, true);
}

void pet_brain_hold_end(pet_brain_t *b)
{
    b->holding = false;
    if (!b->purring) return;
    b->purring = false;
    purr(b, false);
    set_mood(b, PET_HAPPY, 1500);   // let go before the end: a cuddle
    say_pet(b);
}

bool pet_brain_toggle_sleep(pet_brain_t *b)
{
    b->holding = false;
    if (b->purring) {
        b->purring = false;
        purr(b, false);
    }
    if (b->mood == PET_SLEEP) {
        set_mood(b, PET_WAKING, WAKING_TIME);
        b->quiet_ms = 0;
        say_wake(b);
        return false;
    }
    set_mood(b, PET_SLEEP, 0);
    b->digits_at = 0;
    say_sleep(b);
    return true;
}

void pet_brain_sneeze(pet_brain_t *b)
{
    if (asleep(b) || b->purring) return;
    b->sneeze_at = b->now ? b->now : 1;
    say_sneeze(b);
}

void pet_brain_yawn(pet_brain_t *b)
{
    if (asleep(b) || b->purring) return;
    if (b->yawn_at != 0 && b->now - b->yawn_at < YAWN_TIME + 2000) return;
    b->yawn_at = b->now ? b->now : 1;
    say_yawn(b);
}

void pet_brain_show_time(pet_brain_t *b)
{
    if (asleep(b)) return;
    b->digits_at = b->now ? b->now : 1;
}

void pet_brain_wink(pet_brain_t *b)
{
    if (asleep(b) || b->purring) return;
    set_mood(b, PET_HAPPY, 2200);
    b->wink_until = b->now + WINK_TIME;
    b->led_flash_until = b->now + LED_FLASH_TIME;
    chirp(b, 1500, 2100, 50);
}

void pet_brain_set_dance_config(pet_brain_t *b, uint16_t onsets, uint16_t window_ms, uint16_t min_avg)
{
    if (!b) return;
    b->dance_onsets = (uint16_t)clampi(onsets, 2, 8);
    b->dance_window_ms = (uint16_t)clampi(window_ms, 1500, 15000);
    b->dance_min_avg = (uint16_t)clampi(min_avg, 0, 1000);
}

void pet_brain_get_dance_config(const pet_brain_t *b, uint16_t *onsets, uint16_t *window_ms, uint16_t *min_avg)
{
    if (!b) return;
    if (onsets) *onsets = b->dance_onsets;
    if (window_ms) *window_ms = b->dance_window_ms;
    if (min_avg) *min_avg = b->dance_min_avg;
}

const pet_pose_t *pet_brain_pose(const pet_brain_t *b)
{
    return &b->pose;
}

// ---------- hearing: moods ----------

static void react_to_sound(pet_brain_t *b, const hearing_t *h, const pet_world_t *w)
{
    const uint32_t now = b->now;
    const int level = h->level;
    const int avg = h->avg;

    if (level >= LISTEN_LEVEL) b->last_sound = now;

    switch (b->mood) {
    case PET_SLEEP:
        if (level > WAKE_LEVEL) {
            set_mood(b, PET_WAKING, WAKING_TIME);
            b->quiet_ms = 0;
            b->bounce_v = -6 * 16;
            say_wake(b);
        }
        break;

    case PET_DANCE:
        if (h->onset) {
            b->bounce_v = -7 * 16;
            b->dance_side = (int8_t)-b->dance_side;   // sway to the other side
            b->squash_at = now;
        }
        if (now - h->last_onset > DANCE_STOP && w->music != MUSIC_TRACK) set_mood(b, PET_IDLE, 0);
        break;

    default: {
        const bool calm_mood = b->mood != PET_GRUMPY && b->mood != PET_SURPRISED && b->mood != PET_EXCITED;

        // A bang out of a calm room.
        if (calm_mood && h->onset && level > SURPRISE_LEVEL && avg < SURPRISE_CALM) {
            b->surprises[b->surprise_idx] = now;
            b->surprise_idx = (uint8_t)((b->surprise_idx + 1) % GRUMPY_COUNT);
            if (count_since(b->surprises, GRUMPY_COUNT, now, GRUMPY_WINDOW) >= GRUMPY_COUNT) {
                for (int i = 0; i < GRUMPY_COUNT; i++) b->surprises[i] = 0;
                set_mood(b, PET_GRUMPY, GRUMPY_TIME);
                chirp(b, 420, 260, 240);
            } else {
                set_mood(b, PET_SURPRISED, SURPRISE_TIME);
                chirp(b, 700, 1900, 90);
            }
            b->led_flash_until = now + LED_FLASH_TIME;
            b->bounce_v = -9 * 16;
            break;
        }

        // Steady beats: dance.
        // (Only on a beat: the dance stops DANCE_STOP after the last one, which
        // must not be older than that when it starts.)
        if (calm_mood && h->onset && count_since(h->onsets, 8, now, b->dance_window_ms) >= b->dance_onsets &&
            avg > b->dance_min_avg) {
            set_mood(b, PET_DANCE, 0);
            chirp(b, 1200, 1600, 50);
            chirp(b, 1600, 1200, 50);
            break;
        }

        if (timed_out(b)) set_mood(b, PET_IDLE, 0);

        if (b->mood == PET_IDLE || b->mood == PET_LISTEN || b->mood == PET_DROWSY) {
            if (b->quiet_ms > SLEEP_AFTER && !b->holding) {
                set_mood(b, PET_SLEEP, 0);
                say_sleep(b);
            } else if (b->quiet_ms > DROWSY_AFTER) {
                if (b->mood != PET_DROWSY) {
                    set_mood(b, PET_DROWSY, 0);
                    pet_brain_yawn(b);
                }
            } else if (level >= LISTEN_LEVEL) {
                if (b->mood != PET_LISTEN) set_mood(b, PET_LISTEN, 0);
            } else if (b->mood != PET_IDLE && now - b->last_sound > LISTEN_HOLD) {
                set_mood(b, PET_IDLE, 0);
            }
        }
        break;
    }
    }

    // A double clap: it got the message, winks, then shows the time.
    if (h->knock) {
        const uint32_t gap = now - b->last_knock;
        if (b->last_knock != 0 && gap > CLAP_GAP_MIN && gap < CLAP_GAP_MAX &&
            b->mood != PET_DANCE && !asleep(b)) {
            // If the first clap startled it, that no longer counts toward grumpiness.
            const uint8_t last = (uint8_t)((b->surprise_idx + GRUMPY_COUNT - 1) % GRUMPY_COUNT);
            if (b->surprises[last] == b->last_knock) {
                b->surprises[last] = 0;
                b->surprise_idx = last;
            }
            set_mood(b, PET_HAPPY, 2200);
            b->wink_until = now + WINK_TIME;
            b->led_flash_until = now + LED_FLASH_TIME;
            b->digits_at = now + CLOCK_DELAY;
            chirp(b, 1500, 2100, 50);
            b->last_knock = 0;
        } else {
            b->last_knock = now;
        }
    }

    // Voice: a small nod on each syllable.
    if (h->kind == HEAR_VOICE && (b->mood == PET_LISTEN || b->mood == PET_IDLE) &&
        level - h->prev_level > 70 && level > 140 && b->bounce_v > -30) {
        b->bounce_v = -40;
    }

    // Whistle: remember the tune, chirp it back when it ends.
    if (h->kind == HEAR_WHISTLE && !asleep(b) && !b->purring) {
        if (!b->whistling) {
            b->whistling = true;
            b->whistle_start = now;
            b->contour_n = 0;
            b->contour_stride = 1;
            b->contour_tick = 0;
        }
        b->whistle_last = now;
        // Keep the whole tune: when the buffer is full, halve its resolution.
        if (b->contour_n == PET_CONTOUR_MAX) {
            for (int i = 0; i < PET_CONTOUR_MAX / 2; i++) b->contour[i] = b->contour[i * 2];
            b->contour_n = PET_CONTOUR_MAX / 2;
            b->contour_stride *= 2;
        }
        if (b->contour_tick++ % b->contour_stride == 0) b->contour[b->contour_n++] = (uint16_t)h->pitch;
        b->quiet_ms = 0;
    } else if (b->whistling && now - b->whistle_last > WHISTLE_END) {
        b->whistling = false;
        if (b->whistle_last - b->whistle_start > WHISTLE_MIN && b->contour_n >= 8) {
            const int n = ECHO_NOTES;
            for (int i = 0; i < n; i++) {
                const int a = b->contour[i * b->contour_n / n];
                const int c = b->contour[((i + 1) * b->contour_n / n < b->contour_n) ? (i + 1) * b->contour_n / n
                                                                                       : b->contour_n - 1];
                chirp(b, 900 + a * 16 / 10, 900 + c * 16 / 10, ECHO_NOTE_MS);
            }
            b->echo_until = now + n * (ECHO_NOTE_MS + 12) + 300;
            b->bounce_v = -90;
        }
    }
}

// ---------- music (Spotify / playback state) ----------

static void react_to_music(pet_brain_t *b, const hearing_t *h, const pet_world_t *w)
{
    const uint32_t now = b->now;
    const bool active = (w->music == MUSIC_TRACK || w->music == MUSIC_PODCAST);
    const bool started = active && b->last_music != w->music;
    const bool changed = (w->music_seq != 0 && w->music_seq != b->last_music_seq);
    const bool mic_beats = (h->last_onset != 0 && now - h->last_onset <= DANCE_STOP);

    if (b->music_beat_ms == 0) b->music_beat_ms = 520;

    if (started || changed) {
        if (b->mood == PET_SLEEP || b->mood == PET_DROWSY) {
            set_mood(b, PET_WAKING, WAKING_TIME);
            b->quiet_ms = 0;
            b->bounce_v = -5 * 16;
        } else if (changed && !b->purring) {
            b->bounce_v = -6 * 16;
            b->led_flash_until = now + 90;
        }
        b->music_beat_ms = (uint16_t)(480u + (w->music_seq * 37u) % 120u);
        b->next_music_beat = now + b->music_beat_ms;
    }

    if (w->music == MUSIC_TRACK) {
        if (!mic_beats && !asleep(b) && !b->purring &&
            b->mood != PET_SURPRISED && b->mood != PET_GRUMPY &&
            b->mood != PET_EXCITED && b->mood != PET_HAPPY && b->mood != PET_WAKING) {
            if (b->mood != PET_DANCE) {
                set_mood(b, PET_DANCE, 0);
                b->next_music_beat = now + b->music_beat_ms;
            }
            if (!before(now, b->next_music_beat)) {
                b->bounce_v = -5 * 16;
                b->dance_side = (int8_t)-b->dance_side;
                b->squash_at = now;
                b->next_music_beat = now + b->music_beat_ms;
            }
        }
    } else if (w->music == MUSIC_PODCAST) {
        if (b->mood == PET_DANCE && !mic_beats) {
            set_mood(b, PET_LISTEN, 0);
        } else if (b->mood == PET_IDLE) {
            set_mood(b, PET_LISTEN, 0);
        }
        if (b->mood == PET_LISTEN && !b->purring) {
            if (b->next_podcast_nod == 0) {
                b->next_podcast_nod = now + (uint32_t)rnd_range(b, 2000, 4000);
            } else if (!before(now, b->next_podcast_nod)) {
                b->bounce_v = -32;
                b->next_podcast_nod = now + (uint32_t)rnd_range(b, 3500, 5500);
            }
        }
    } else {
        if (b->last_music == MUSIC_PODCAST && b->mood == PET_LISTEN && h->level < LISTEN_LEVEL) {
            set_mood(b, PET_IDLE, 0);
        }
    }

    b->last_music = w->music;
    b->last_music_seq = w->music_seq;
}

// ---------- the world: time and weather ----------

static void live_in_the_world(pet_brain_t *b, const pet_world_t *w)
{
    const uint32_t now = b->now;

    if (w->weather != b->last_weather) {
        b->last_weather = w->weather;
        b->next_lightning = now + 2500;
        b->next_shiver = now;
        b->next_look_up = now + 1500;
    }

    // Lightning: a flash, and it jumps (or wakes up).
    if (w->weather == WEATHER_STORM && !before(now, b->next_lightning)) {
        b->next_lightning = now + (uint32_t)rnd_range(b, 6000, 10000);
        b->lightning_at = now;
        b->led_flash_until = now + LED_FLASH_TIME;
        if (asleep(b)) {
            set_mood(b, PET_WAKING, WAKING_TIME);
            say_wake(b);
        } else if (!b->purring) {
            set_mood(b, PET_SURPRISED, SURPRISE_TIME);
            chirp(b, 700, 1900, 90);
        }
        b->bounce_v = -9 * 16;
    }

    // Bedtime: a yawn every quarter of an hour between 22:00 and 23:00.
    const int m = w->minute_of_day;
    if (m >= BEDTIME && m < BEDTIME + 60 && m / 15 != b->yawn_slot && b->mood == PET_IDLE && b->act == PET_ACT_NONE) {
        b->yawn_slot = m / 15;
        pet_brain_yawn(b);
    }

    // Now and then, a sneeze (suppressed while music/podcast is playing).
    if (b->next_sneeze == 0) b->next_sneeze = now + (uint32_t)rnd_range(b, SNEEZE_MIN_GAP, SNEEZE_MAX_GAP);
    if (!before(now, b->next_sneeze)) {
        b->next_sneeze = now + (uint32_t)rnd_range(b, SNEEZE_MIN_GAP, SNEEZE_MAX_GAP);
        if (b->mood == PET_IDLE && b->act == PET_ACT_NONE &&
            w->music != MUSIC_TRACK && w->music != MUSIC_PODCAST) {
            pet_brain_sneeze(b);
        }
    }
}

// ---------- pose ----------

static void base_pose(pet_brain_t *b, pet_pose_t *p, bool *glances, int blink)
{
    const uint32_t now = b->now;
    const uint32_t t = now - b->mood_since;
    *p = (pet_pose_t){
        .eye_w = 54, .eye_h = 66, .gap = 104,
        .left_scale = 100, .right_scale = 100,
        .blink_l = PET_BLINK_SAME, .blink_r = PET_BLINK_SAME,
        .color = COLOR_NORMAL,
    };
    *glances = true;

    switch (b->mood) {
    case PET_IDLE:
        break;
    case PET_LISTEN:
        p->eye_w = 56;
        p->eye_h = 72;
        p->look_y = -6;
        p->color = COLOR_BRIGHT;
        break;
    case PET_SURPRISED:
        p->eye_w = 66;
        p->eye_h = 84;
        p->look_y = -8;
        p->color = COLOR_SURPRISE;
        *glances = false;
        blink = 0;
        break;
    case PET_HAPPY:
        p->lid_bottom = 52;
        p->cheeks = 200;
        p->look_y = -2;
        *glances = false;
        break;
    case PET_EXCITED: {
        const int pulse = tri(t, 360, 6) + 6;   // 0..12
        p->eye_w = (int16_t)(58 + pulse);
        p->eye_h = (int16_t)(66 + pulse);
        p->lid_bottom = 48;
        p->cheeks = 255;
        p->color = COLOR_BRIGHT;
        p->look_x = (int16_t)tri(t, 520, 8);
        *glances = false;
        blink = 0;
        if (t % 520 < 40 && b->bounce_v > -16) b->bounce_v = -6 * 16;
        break;
    }
    case PET_DANCE: {
        // Sways to one side on each beat, squashes a little on it.
        const uint32_t d = now - b->squash_at;
        const int squash = d < 360 ? (int)((360 - d) * (360 - d) * 100 / (360 * 360)) : 0;
        p->lid_bottom = 45;
        p->cheeks = 160;
        p->look_x = (int16_t)(b->dance_side * 14);
        p->eye_h = (int16_t)(66 - 10 * squash / 100);
        p->eye_w = (int16_t)(54 + 4 * squash / 100);
        *glances = false;
        break;
    }
    case PET_GRUMPY:
        p->eye_w = 60;
        p->eye_h = 50;
        p->lid_top = 42;
        p->look_y = 4;
        p->color = COLOR_GRUMPY;
        *glances = false;
        break;
    case PET_DROWSY:
        p->lid_top = 48;
        p->look_y = 6;
        p->color = COLOR_DROWSY;
        break;
    case PET_SLEEP:
        p->look_y = 10;
        p->color = COLOR_SLEEP;
        p->zzz = 1;
        *glances = false;
        blink = 92 + tri(now, 4000, 4);          // slow breathing
        break;
    case PET_WAKING:
        p->eye_w = 60;
        p->eye_h = 74;
        p->color = COLOR_BRIGHT;
        if (t < 500) blink = (int)(t < 250 ? 100 - t * 100 / 250 : 0);
        break;
    }
    p->blink = (uint8_t)clampi(blink, 0, 100);
}

// Scenes, the halo and the world, on top of the mood's pose.
static void layer_pose(pet_brain_t *b, pet_pose_t *p, bool glances, const hearing_t *h, const pet_world_t *w)
{
    const uint32_t now = b->now;
    b->act = PET_ACT_NONE;

    // Gaze: a whistle leads the eyes by its pitch; otherwise they glance toward the glow.
    if (b->whistling && !asleep(b)) {
        b->act = PET_ACT_WHISTLE;
        p->look_y = (int16_t)(16 - h->pitch * 38 / HEAR_MAX);
        p->look_x = (int16_t)tri(now, 3140, 5);
        p->eye_h += 6;
        p->eye_w += 2;
        p->color = COLOR_BRIGHT;
        p->left_scale = p->right_scale = 104;
    } else if (glances && h->glow > 300 && (b->mood == PET_IDLE || b->mood == PET_LISTEN)) {
        const float a = (float)h->angle * 3.14159265f / 180.0f;
        p->look_x = (int16_t)(sinf(a) * 16.0f);
        p->look_y = (int16_t)(-cosf(a) * 10.0f);
    }

    if (before(now, b->echo_until)) {
        b->act = PET_ACT_ECHO;
        p->lid_bottom = (uint8_t)maxi(p->lid_bottom, 40);
        p->cheeks = (uint8_t)maxi(p->cheeks, 170);
        p->look_y = -4;
    }

    if (before(now, b->wink_until)) {
        b->act = PET_ACT_WINK;
        p->blink_r = 100;
        p->cheeks = (uint8_t)maxi(p->cheeks, 180);
        p->lid_bottom = (uint8_t)maxi(p->lid_bottom, 34);
    }

    // The time in the eyes.
    p->digits = 0;
    if (b->digits_at != 0 && !before(now, b->digits_at)) {
        const uint32_t t = now - b->digits_at;
        if (t < CLOCK_IN) p->digits = (uint8_t)(t * 100 / CLOCK_IN);
        else if (t < CLOCK_TIME - CLOCK_IN) p->digits = 100;
        else if (t < CLOCK_TIME) p->digits = (uint8_t)((CLOCK_TIME - t) * 100 / CLOCK_IN);
        else b->digits_at = 0;
        if (p->digits > 0) b->act = PET_ACT_CLOCK;
    }

    // Yawn: eyes squash, close slowly, reopen halfway.
    if (b->yawn_at != 0) {
        const uint32_t t = now - b->yawn_at;
        if (t < 450) {
            const int s = (int)(t * 100 / 450);
            p->eye_h -= (int16_t)(26 * s / 100);
            p->eye_w += (int16_t)(8 * s / 100);
            p->look_y -= (int16_t)(5 * s / 100);
            p->blink = 0;
        } else if (t < 1700) {
            const int s = (int)((t - 450) * 100 / 1250);
            p->eye_h -= 26;
            p->eye_w += 8;
            p->blink = (uint8_t)(90 * (s * 16 / 10 > 100 ? 100 : s * 16 / 10) / 100);
            p->face_y -= 4;
        } else if (t < YAWN_TIME) {
            const int s = (int)((t - 1700) * 100 / 500);
            p->lid_top = (uint8_t)maxi(p->lid_top, 45 * s / 100);
            p->blink = (uint8_t)(90 * (100 - s) / 100);
        } else {
            b->yawn_at = 0;
        }
        if (b->yawn_at != 0) b->act = PET_ACT_YAWN;
    }

    // Sneeze: "ah... ah..." with the eyes going up, then the shake.
    if (b->sneeze_at != 0) {
        const uint32_t t = now - b->sneeze_at;
        if (t < 850) {
            const int s = t < 380 ? (int)(t * 100 / 380) : t < 520 ? 100 : 60 + (int)((t - 520) * 60 / 330);
            p->look_y = (int16_t)(-10 - 6 * s / 100);
            p->eye_h += (int16_t)(8 * s / 100);
            p->lid_bottom = (uint8_t)(18 * s / 100);
            p->blink = 0;
        } else if (t < 1050) {
            p->blink = 100;
            p->face_y += 10;
            p->shake_x = (int8_t)tri(t, 88, 5);
        } else if (t < SNEEZE_TIME) {
            const int r = (int)((t - 1050) * 100 / 650);
            p->lid_bottom = (uint8_t)(36 * (100 - r) / 100);
            p->shake_x = (int8_t)(tri(t, 113, 3) * (100 - r) / 100);
        } else {
            b->sneeze_at = 0;
        }
        if (b->sneeze_at != 0) b->act = PET_ACT_SNEEZE;
    }

    // Purr while the button is held.
    if (b->purring) {
        b->act = PET_ACT_PURR;
        p->lid_bottom = 56;
        p->cheeks = 230;
        p->look_y = -2;
        p->look_x = 0;
        p->color = COLOR_BRIGHT;
        p->face_y += (int16_t)tri(now, 88, 1);
        p->blink = 0;
    }
    if (b->holding) {
        const int full = PET_HOLD_FULL_MS - PET_HOLD_START_MS;
        p->charge = (uint8_t)clampi((int)((now - b->hold_since) * 100 / full), 1, 100);
    }

    // Weather.
    if (!asleep(b)) {
        switch (w->weather) {
        case WEATHER_COLD:
            if (!before(now, b->next_shiver)) {
                b->shiver_until = now + 650;
                b->next_shiver = now + (uint32_t)rnd_range(b, 2200, 4200);
            }
            if (before(now, b->shiver_until)) p->shake_x = (int8_t)tri(now, 56, 2);
            p->color = mix(p->color, COLOR_COLD, 35);
            break;
        case WEATHER_HOT:
            p->lid_top = (uint8_t)maxi(p->lid_top, 28);
            p->color = mix(p->color, COLOR_HOT, 25);
            break;
        case WEATHER_RAIN:
            if (glances && !b->whistling) {
                if (!before(now, b->next_look_up)) {
                    b->look_up_until = now + 1100;
                    b->next_look_up = now + (uint32_t)rnd_range(b, 3500, 6500);
                }
                if (before(now, b->look_up_until)) {
                    p->look_y = -16;
                    p->look_x = (int16_t)tri(now, 1900, 10);
                }
            }
            break;
        default:
            break;
        }
    }
    if (w->weather == WEATHER_STORM && b->lightning_at != 0) {
        const uint32_t t = now - b->lightning_at;
        p->screen_flash = t < 70 ? 102 : t < 140 ? 46 : 0;
    }

    // Wi-Fi lost: it keeps glancing up at the three dots, puzzled.
    if (w->net == NET_DOWN && glances && !b->whistling && w->weather != WEATHER_RAIN) {
        if (!before(now, b->next_look_up)) {
            b->look_up_until = now + 1300;
            b->next_look_up = now + 5200;
        }
        if (before(now, b->look_up_until)) {
            p->look_y = -18;
            p->look_x = -4;
            p->left_scale = 112;
            p->right_scale = 96;
        }
    }

    // Night: dimmer eyes.
    const int m = w->minute_of_day;
    if (m >= 0 && (m >= BEDTIME || m < NIGHT_END) && b->mood != PET_SURPRISED && b->mood != PET_GRUMPY) {
        p->color = mix(p->color, COLOR_DROWSY, 45);
    }

    // The glow on the edge.
    p->halo_angle = (uint16_t)h->angle;
    p->halo_glow = (uint16_t)(asleep(b) || b->purring ? 0 : h->glow);
    if (h->kind != HEAR_SILENCE) b->pose.halo_color = hear_kind_color(h->kind);
    p->halo_color = b->pose.halo_color ? b->pose.halo_color : COLOR_NORMAL;
    if ((w->music == MUSIC_TRACK || w->music == MUSIC_PODCAST) && !asleep(b) && !b->purring) {
        const uint32_t mc = w->music_color ? w->music_color : 0x1db954;
        if (h->glow < 220) {
            if (w->music == MUSIC_TRACK) {
                const uint32_t sd = now - b->squash_at;
                const int beat_boost = sd < 260 ? (int)((260 - sd) * 260 / 260) : 0;
                p->halo_angle = (uint16_t)((now / 14) % 360);
                p->halo_glow = (uint16_t)clampi(320 + tri(now, 2400, 60) + beat_boost, 260, 680);
            } else {
                p->halo_angle = (uint16_t)((180 + tri(now, 6000, 45) + 360) % 360);
                p->halo_glow = (uint16_t)clampi(260 + tri(now, 3200, 90), 140, 380);
            }
            p->halo_color = mc;
        } else if (h->kind == HEAR_MUSIC) {
            p->halo_color = mc;
        }
    }
    p->led_flash = before(now, b->led_flash_until);
}

void pet_brain_step(pet_brain_t *b, uint32_t now, const hearing_t *h, const pet_world_t *w)
{
    uint32_t dt = b->now ? now - b->now : 0;
    if (dt > 200) dt = 200;
    b->now = now;
    const bool music_active = (w->music == MUSIC_TRACK || w->music == MUSIC_PODCAST);
    b->quiet_ms = (h->level < QUIET_LEVEL && !b->whistling && !music_active) ? b->quiet_ms + dt : 0;

    react_to_sound(b, h, w);
    react_to_music(b, h, w);
    live_in_the_world(b, w);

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

    // ----- pose -----
    pet_pose_t p;
    bool glances;
    base_pose(b, &p, &glances, blink);
    if (glances) {
        p.look_x += b->glance_x;
        p.look_y += b->glance_y;
        if ((int32_t)(now - b->curious_until) < 0) {
            p.left_scale = b->curious_left ? 116 : 90;
            p.right_scale = b->curious_left ? 90 : 116;
        }
    }
    p.face_y = (int16_t)(b->bounce_y / 16);
    layer_pose(b, &p, glances, h, w);
    b->pose = p;
}
