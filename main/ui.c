// The companion on the round screen: feeds it sound and the world, echoes it on the
// LEDs, and turns the button into gestures. One creature, one screen.
#include "ui.h"

#include <string.h>

#include "audio.h"
#include "console.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "glow.h"
#include "hearing.h"
#include "leds.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "pet_brain.h"
#include "pet_face.h"
#include "world.h"

#ifndef UI_STATS
#define UI_STATS 0   // 1 = log frame rate and sound levels every 5 s
#endif

#define FRAME_MS         40      // 25 fps

static SemaphoreHandle_t s_cap_req_mutex;
static SemaphoreHandle_t s_cap_mutex;
static SemaphoreHandle_t s_cap_done_sem;
static bool s_cap_pending;
static bool s_cap_ok;
static display_strip_cb_t s_cap_cb;
static void *s_cap_ctx;

// What the companion hears, updated once per frame.
static hearing_t s_hearing;
static audio_frame_t s_frame;
static pet_world_t s_world;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

// ---------- companion ----------

static pet_brain_t s_pet;

static void companion_update(void)
{
    const uint32_t now = now_ms();
    static pet_mood_t last_mood = PET_IDLE;
    static pet_act_t last_act = PET_ACT_NONE;

    pet_brain_step(&s_pet, now, &s_hearing, &s_world);
    pet_face_render(pet_brain_pose(&s_pet), now, &s_world);

    if (s_pet.mood != last_mood) {
        ESP_LOGI("pet", "%s -> %s", pet_mood_name(last_mood), pet_mood_name(s_pet.mood));
        console_emit_mood_event(pet_mood_name(last_mood), pet_mood_name(s_pet.mood));
        last_mood = s_pet.mood;
    }
    if (s_pet.act != last_act) {
        if (s_pet.act != PET_ACT_NONE) {
            ESP_LOGI("pet", "scene: %s", pet_act_name(s_pet.act));
            console_emit_scene_event(pet_act_name(s_pet.act));
        }
        last_act = s_pet.act;
    }
}

// ---------- LEDs ----------

// The RGB LEDs (if enabled in menuconfig) echo the screen: the glow of the
// sound, or the creature's eyes; a slow blue breath while it sleeps; a white
// flash when it jumps or winks.
static void update_leds(void)
{
    static int r_x16, g_x16, b_x16, a_x100;
    const uint32_t now = now_ms();
    const pet_pose_t *pose = pet_brain_pose(&s_pet);
    const int glow = pose->halo_glow;   // 0..1000
    uint32_t color;
    int alpha;   // 0..100

    if (s_pet.mood == PET_SLEEP) {
        color = 0x2a5cff;
        alpha = 12 + 15 + (lv_trigo_sin((int16_t)((now * 360 / 4000) % 360)) * 15 >> LV_TRIGO_SHIFT);
    } else if (pose->headphones) {
        color = s_world.music_color ? s_world.music_color : 0x1db954;
        alpha = 34 + (lv_trigo_sin((int16_t)((now * 360 / 2400) % 360)) * 14 >> LV_TRIGO_SHIFT);
    } else {
        color = glow > 150 ? pose->halo_color : pose->color;
        alpha = 14 + 55 * glow / 1000;
    }
    if (pose->led_flash) {
        color = 0xffffff;
        alpha = 85;
    }

    // Ease the colour (40 %) and the brightness (35 %) per frame.
    r_x16 += ((int)((color >> 16) & 0xff) * 16 - r_x16) * 4 / 10;
    g_x16 += ((int)((color >> 8) & 0xff) * 16 - g_x16) * 4 / 10;
    b_x16 += ((int)(color & 0xff) * 16 - b_x16) * 4 / 10;
    a_x100 += (alpha * 100 - a_x100) * 35 / 100;
    const uint32_t r = (uint32_t)(r_x16 / 16 * a_x100 / 10000);
    const uint32_t g = (uint32_t)(g_x16 / 16 * a_x100 / 10000);
    const uint32_t b = (uint32_t)(b_x16 / 16 * a_x100 / 10000);
    leds_set((r << 16) | (g << 8) | b);
}

// ---------- frame ----------

static void frame_timer_cb(lv_timer_t *t)
{
    (void)t;
    audio_get_frame(&s_frame);
    const hear_input_t in = {
        .level = s_frame.level,
        .bands = s_frame.bands,
        .tonal = s_frame.tonal,
        .pitch_hz = s_frame.pitch_hz,
    };
    hearing_step(&s_hearing, now_ms(), &in);
    world_get(&s_world);

    companion_update();
    update_leds();
    console_on_audio_frame(now_ms(), &s_hearing, &s_frame);

#if UI_STATS
    static int frames;
    static int64_t since;
    const int64_t now = esp_timer_get_time();
    if (since == 0) since = now;
    if (++frames, now - since >= 5000000) {
        ESP_LOGI("ui", "%d.%d fps, level %d avg %d, %s, centroid %d, tonal %d at %d Hz, heap %u",
                 frames * 10 / 5 / 10, frames * 10 / 5 % 10, s_hearing.level, s_hearing.avg,
                 hear_kind_name(s_hearing.kind), s_hearing.centroid, s_frame.tonal, s_frame.pitch_hz,
                 (unsigned)esp_get_free_heap_size());
        frames = 0;
        since = now;
    }
#endif

    display_strip_cb_t cap_cb = NULL;
    void *cap_ctx = NULL;
    if (s_cap_mutex && xSemaphoreTake(s_cap_mutex, 0) == pdTRUE) {
        if (s_cap_pending) {
            cap_cb = s_cap_cb;
            cap_ctx = s_cap_ctx;
        }
        xSemaphoreGive(s_cap_mutex);
    }
    if (cap_cb) {
        const bool ok = display_capture(cap_cb, cap_ctx);
        if (xSemaphoreTake(s_cap_mutex, portMAX_DELAY) == pdTRUE) {
            s_cap_ok = ok;
            s_cap_pending = false;
            s_cap_cb = NULL;
            s_cap_ctx = NULL;
            xSemaphoreGive(s_cap_mutex);
        }
        xSemaphoreGive(s_cap_done_sem);
    }
}

bool ui_play_scene(const char *name)
{
    if (!name) return false;
    enum { SC_SNEEZE, SC_YAWN, SC_CLOCK, SC_SLEEP, SC_WINK } sc;
    if (strcmp(name, "sneeze") == 0) sc = SC_SNEEZE;
    else if (strcmp(name, "yawn") == 0) sc = SC_YAWN;
    else if (strcmp(name, "clock") == 0) sc = SC_CLOCK;
    else if (strcmp(name, "sleep") == 0) sc = SC_SLEEP;
    else if (strcmp(name, "wink") == 0) sc = SC_WINK;
    else return false;

    switch (sc) {
    case SC_SNEEZE: pet_brain_sneeze(&s_pet); break;
    case SC_YAWN:   pet_brain_yawn(&s_pet); break;
    case SC_CLOCK:  pet_brain_show_time(&s_pet); break;
    case SC_SLEEP:  pet_brain_toggle_sleep(&s_pet); break;
    case SC_WINK:   pet_brain_wink(&s_pet); break;
    }
    return true;
}

void ui_get_status(ui_status_t *out)
{
    if (!out) return;
    out->mood = pet_mood_name(s_pet.mood);
    out->act = pet_act_name(s_pet.act);
    out->level = s_hearing.level;
    out->avg = s_hearing.avg;
    out->sound_kind = hear_kind_name(s_hearing.kind);
    out->centroid = s_hearing.centroid;
    out->tonal = s_frame.tonal;
    out->pitch_hz = s_frame.pitch_hz;
    out->angle = s_hearing.angle;
    out->glow = s_hearing.glow;
    memcpy(out->bands, s_frame.bands, sizeof(out->bands));
    out->heap_free = (uint32_t)esp_get_free_heap_size();
    out->uptime_ms = now_ms();
}

void ui_audio_cfg_defaults(ui_audio_cfg_t *cfg)
{
    if (!cfg) return;
    hearing_config_defaults(&cfg->hear);
    cfg->dance_onsets = 5;
    cfg->dance_window_ms = 6000;
    cfg->dance_min_avg = 90;
}

void ui_get_audio_cfg(ui_audio_cfg_t *out)
{
    if (!out) return;
    hearing_get_config(&s_hearing, &out->hear);
    pet_brain_get_dance_config(&s_pet, &out->dance_onsets, &out->dance_window_ms, &out->dance_min_avg);
}

void ui_set_audio_cfg(const ui_audio_cfg_t *cfg)
{
    if (!cfg) return;
    hearing_set_config(&s_hearing, &cfg->hear);
    pet_brain_set_dance_config(&s_pet, cfg->dance_onsets, cfg->dance_window_ms, cfg->dance_min_avg);
}

bool ui_request_screenshot(display_strip_cb_t cb, void *ctx, uint32_t timeout_ms)
{
    if (!cb || !s_cap_req_mutex || !s_cap_mutex || !s_cap_done_sem) return false;
    if (xSemaphoreTake(s_cap_req_mutex, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) return false;

    xSemaphoreTake(s_cap_done_sem, 0);
    xSemaphoreTake(s_cap_mutex, portMAX_DELAY);
    s_cap_cb = cb;
    s_cap_ctx = ctx;
    s_cap_ok = false;
    s_cap_pending = true;
    xSemaphoreGive(s_cap_mutex);

    bool ok = false;
    if (xSemaphoreTake(s_cap_done_sem, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
        xSemaphoreTake(s_cap_mutex, portMAX_DELAY);
        ok = s_cap_ok;
        xSemaphoreGive(s_cap_mutex);
    } else {
        xSemaphoreTake(s_cap_mutex, portMAX_DELAY);
        s_cap_pending = false;
        s_cap_cb = NULL;
        s_cap_ctx = NULL;
        xSemaphoreGive(s_cap_mutex);
    }

    xSemaphoreGive(s_cap_req_mutex);
    return ok;
}

void ui_click(void)
{
    pet_brain_click(&s_pet);
}

void ui_double_click(void)
{
    if (s_pet.mood == PET_SLEEP) {
        pet_brain_click(&s_pet);   // wake it first
    } else if (s_world.music != MUSIC_NONE && pet_face_show_track()) {
        audio_chirp(1500, 2100, 60);
    } else {
        pet_brain_show_time(&s_pet);
    }
}

void ui_hold_start(void)
{
    pet_brain_hold_start(&s_pet);
}

void ui_hold_end(void)
{
    pet_brain_hold_end(&s_pet);
}

void ui_long_press(void)
{
    pet_brain_toggle_sleep(&s_pet);
}

void ui_init(void)
{
    static const pet_voice_t voice = {
        .chirp = audio_chirp,
        .vibrato = audio_vibrato,
        .noise = audio_noise,
        .rest = audio_rest,
        .purr = audio_purr,
    };
    glow_init();
    hearing_init(&s_hearing, esp_random());
    pet_brain_init(&s_pet, esp_random(), &voice);
    world_get(&s_world);
    lv_obj_t *screen = pet_face_create();

    s_cap_req_mutex = xSemaphoreCreateMutex();
    s_cap_mutex = xSemaphoreCreateMutex();
    s_cap_done_sem = xSemaphoreCreateBinary();

    companion_update();
    lv_screen_load(screen);
    lv_timer_create(frame_timer_cb, FRAME_MS, NULL);
}
