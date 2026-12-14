// Audio: ES8311 codec (I2C control + I2S data), microphone analysis and beeps.
//
// One task does everything: it reads the microphone in blocks of FFT_N samples,
// computes a loudness level and a spectrum, and plays queued tones in between.
// Levels adapt to the room: each value tracks its own noise floor, so the
// faces react to changes in sound rather than to an absolute volume.
#include "audio.h"

#include <math.h>
#include <string.h>

#include "board.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "fft.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "audio";

#define MIC_GAIN_DB      30.0f
#define SPEAKER_VOLUME   70     // 0..100
#define TONE_AMPLITUDE   12000
#define FADE_SAMPLES     48     // 3 ms fade in/out, avoids clicks
#define PA_SETTLE_MS     10
#define LEVEL_RANGE_DB   35.0f  // floor .. floor + range maps to 0 .. AUDIO_MAX
#define BAND_RANGE_DB    30.0f
// Each value keeps a noise floor: a slow moving average of its own dB level
// (~8 s to rise, ~0.3 s to fall). Only what pops out of it is shown.
#define FLOOR_RISE       0.002f
#define FLOOR_FALL       0.05f
#define FLOOR_MARGIN_DB  5.0f
#define FIRST_BIN        2      // 125 Hz
#define LAST_BIN         112    // 7 kHz

#define MIC_MUTE_BLOCKS  10     // ~160 ms ignored after playback (our own echo)
#define TONAL_FIRST_BIN  7      // 440 Hz: whistles and sung notes live between these
#define TONAL_LAST_BIN   72     // 4.5 kHz

// Purr: a low buzz whose loudness flutters ~23 times a second.
#define PURR_HZ          190
#define PURR_FLUTTER_HZ  23
#define PURR_AMPLITUDE   9000
#define VIBRATO_HZ       6
#define VIBRATO_PCT      3

typedef enum { TONE_GLIDE, TONE_VIBRATO, TONE_NOISE, TONE_REST } tone_kind_t;

typedef struct {
    uint8_t kind;         // tone_kind_t
    uint16_t freq_start;  // Hz; the pitch slides linearly to freq_end (noise: band centre)
    uint16_t freq_end;
    uint16_t duration_ms;
} tone_t;

static esp_codec_dev_handle_t s_mic;
static esp_codec_dev_handle_t s_speaker;
static QueueHandle_t s_tones;

static volatile int s_level;
static volatile uint16_t s_bands[AUDIO_BANDS];
static volatile int s_tonal;
static volatile int s_pitch_hz;
static volatile bool s_purr;
static uint8_t s_band_edge[AUDIO_BANDS + 1];
static int16_t s_sine[256];

// ---------- codec setup ----------

static esp_err_t codec_init(void)
{
    i2c_master_bus_handle_t i2c_bus;
    const i2c_master_bus_config_t i2c_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = BOARD_I2C_PIN_SDA,
        .scl_io_num = BOARD_I2C_PIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&i2c_cfg, &i2c_bus), TAG, "i2c bus");

    i2s_chan_handle_t tx, rx;
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = 6;
    chan_cfg.dma_frame_num = 240;
    chan_cfg.auto_clear_after_cb = true;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &tx, &rx), TAG, "i2s channels");

    const i2s_std_config_t std_cfg = {
        .clk_cfg = {
            .sample_rate_hz = AUDIO_SAMPLE_RATE,
            .clk_src = I2S_CLK_SRC_DEFAULT,
            .mclk_multiple = I2S_MCLK_MULTIPLE_256,
        },
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BOARD_I2S_PIN_MCLK,
            .bclk = BOARD_I2S_PIN_BCLK,
            .ws = BOARD_I2S_PIN_WS,
            .dout = BOARD_I2S_PIN_DOUT,
            .din = BOARD_I2S_PIN_DIN,
        },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(tx, &std_cfg), TAG, "i2s tx");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(rx, &std_cfg), TAG, "i2s rx");

    audio_codec_i2s_cfg_t data_cfg = {.port = I2S_NUM_0, .rx_handle = rx, .tx_handle = tx};
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&data_cfg);

    audio_codec_i2c_cfg_t ctrl_cfg = {
        .port = I2C_NUM_0,
        .addr = ES8311_CODEC_DEFAULT_ADDR,
        .bus_handle = i2c_bus,
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&ctrl_cfg);
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    if (!data_if || !ctrl_if || !gpio_if) return ESP_FAIL;

    // The speaker amplifier is driven by hand (see play_tones), so pa_pin = -1.
    es8311_codec_cfg_t es_cfg = {
        .ctrl_if = ctrl_if,
        .gpio_if = gpio_if,
        .pa_pin = -1,
        .use_mclk = true,
        .hw_gain = {.pa_voltage = 5.0f, .codec_dac_voltage = 3.3f},
    };

    es_cfg.codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC;
    const audio_codec_if_t *dac_if = es8311_codec_new(&es_cfg);
    es_cfg.codec_mode = ESP_CODEC_DEV_WORK_MODE_ADC;
    const audio_codec_if_t *adc_if = es8311_codec_new(&es_cfg);
    if (!dac_if || !adc_if) return ESP_FAIL;

    esp_codec_dev_cfg_t out_cfg = {.dev_type = ESP_CODEC_DEV_TYPE_OUT, .codec_if = dac_if, .data_if = data_if};
    esp_codec_dev_cfg_t in_cfg = {.dev_type = ESP_CODEC_DEV_TYPE_IN, .codec_if = adc_if, .data_if = data_if};
    s_speaker = esp_codec_dev_new(&out_cfg);
    s_mic = esp_codec_dev_new(&in_cfg);
    if (!s_speaker || !s_mic) return ESP_FAIL;

    esp_codec_dev_sample_info_t fs = {
        .bits_per_sample = 16,
        .channel = 1,
        .sample_rate = AUDIO_SAMPLE_RATE,
        .mclk_multiple = 256,
    };
    ESP_RETURN_ON_FALSE(esp_codec_dev_open(s_speaker, &fs) == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "open speaker");
    ESP_RETURN_ON_FALSE(esp_codec_dev_open(s_mic, &fs) == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "open mic");
    esp_codec_dev_set_out_vol(s_speaker, SPEAKER_VOLUME);
    esp_codec_dev_set_in_gain(s_mic, MIC_GAIN_DB);
    return ESP_OK;
}

static void pa_init(void)
{
    const gpio_config_t io = {.pin_bit_mask = 1ULL << BOARD_PA_PIN_EN, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&io);
    gpio_set_level(BOARD_PA_PIN_EN, 0);
}

// ---------- tones ----------

static int16_t s_buf[256];

static void pa_on(void)
{
    gpio_set_level(BOARD_PA_PIN_EN, 1);
    vTaskDelay(pdMS_TO_TICKS(PA_SETTLE_MS));
}

static void pa_off(void)
{
    // Push silence through the DMA buffers so the tail plays before muting.
    memset(s_buf, 0, sizeof(s_buf));
    for (int i = 0; i < 6; i++) esp_codec_dev_write(s_speaker, s_buf, sizeof(s_buf));
    gpio_set_level(BOARD_PA_PIN_EN, 0);
}

static int fade(int amplitude, int done, int total)
{
    if (done < FADE_SAMPLES) amplitude = amplitude * done / FADE_SAMPLES;
    if (total - done < FADE_SAMPLES) amplitude = amplitude * (total - done) / FADE_SAMPLES;
    return amplitude;
}

static void play_one(const tone_t *tone)
{
    const int total = AUDIO_SAMPLE_RATE * tone->duration_ms / 1000;
    const int64_t inc0 = ((int64_t)tone->freq_start << 32) / AUDIO_SAMPLE_RATE;
    const int64_t inc1 = ((int64_t)tone->freq_end << 32) / AUDIO_SAMPLE_RATE;
    const uint32_t lfo_inc = (uint32_t)(((uint64_t)VIBRATO_HZ << 32) / AUDIO_SAMPLE_RATE);
    // Noise: a 16-bit LFSR through two one-pole low-passes; their difference is a band-pass.
    // One-pole coefficient ~ 2 pi fc / fs, in Q15: cut-offs at 1.5 x and / 1.5 the centre.
    int32_t a_hi = (int32_t)((int64_t)9 * tone->freq_start * 32768 / AUDIO_SAMPLE_RATE);
    const int32_t a_lo = (int32_t)((int64_t)4 * tone->freq_start * 32768 / AUDIO_SAMPLE_RATE);
    if (a_hi > 32767) a_hi = 32767;
    static uint16_t lfsr = 0xace1;
    int32_t lp_hi = 0, lp_lo = 0;
    uint32_t phase = 0, lfo = 0;

    for (int done = 0; done < total;) {
        const int n = (total - done) < 256 ? (total - done) : 256;
        for (int i = 0; i < n; i++, done++) {
            int32_t v = 0;
            switch (tone->kind) {
            case TONE_GLIDE:
                v = (s_sine[phase >> 24] * fade(TONE_AMPLITUDE, done, total)) >> 15;
                phase += (uint32_t)(inc0 + (inc1 - inc0) * done / total);
                break;
            case TONE_VIBRATO: {
                // Swell in over 80 ms, fade out over the last third.
                int env = TONE_AMPLITUDE;
                const int attack = AUDIO_SAMPLE_RATE * 80 / 1000;
                if (done < attack) env = env * done / attack;
                if (done > total * 2 / 3) env = env * (total - done) / (total - total * 2 / 3);
                const int64_t inc = inc0 + (inc1 - inc0) * done / total;
                v = (s_sine[phase >> 24] * env) >> 15;
                phase += (uint32_t)(inc + (inc * s_sine[lfo >> 24] >> 15) * VIBRATO_PCT / 100);
                lfo += lfo_inc;
                break;
            }
            case TONE_NOISE: {
                lfsr = (uint16_t)((lfsr >> 1) ^ (-(lfsr & 1u) & 0xb400u));
                const int32_t x = (int16_t)lfsr;
                lp_hi += ((x - lp_hi) * a_hi) >> 15;
                lp_lo += ((x - lp_lo) * a_lo) >> 15;
                // Sharp attack, linear decay: a "tchoo".
                int amp = TONE_AMPLITUDE * 3 / 2 * (total - done) / total;
                if (done < FADE_SAMPLES) amp = amp * done / FADE_SAMPLES;
                v = ((lp_hi - lp_lo) * amp) >> 14;
                break;
            }
            case TONE_REST:
                v = 0;
                break;
            }
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            s_buf[i] = (int16_t)v;
        }
        esp_codec_dev_write(s_speaker, s_buf, n * sizeof(int16_t));
    }
}

static void play_tones(const tone_t *first)
{
    tone_t tone = *first;
    pa_on();
    do {
        play_one(&tone);
    } while (xQueueReceive(s_tones, &tone, 0) == pdTRUE);
    pa_off();
}

static void play_purr(void)
{
    const uint32_t inc = (uint32_t)(((uint64_t)PURR_HZ << 32) / AUDIO_SAMPLE_RATE);
    const uint32_t flutter_inc = (uint32_t)(((uint64_t)PURR_FLUTTER_HZ << 32) / AUDIO_SAMPLE_RATE);
    uint32_t phase = 0, flutter = 0;
    int amp = 0;
    // The mic is not read meanwhile: report silence, not the last sound heard.
    s_level = 0;
    s_tonal = 0;
    for (int b = 0; b < AUDIO_BANDS; b++) s_bands[b] = 0;
    pa_on();
    while (s_purr || amp > 0) {
        for (int i = 0; i < 256; i++) {
            // Ease the loudness in and out so it never clicks.
            const int target = s_purr ? PURR_AMPLITUDE : 0;
            if (amp < target) amp += 8;
            else if (amp > target) amp -= 8;
            if (amp < 0) amp = 0;
            // Fundamental plus its octave: a buzz the tiny speaker can render.
            const int32_t wave = (s_sine[phase >> 24] * 3 + s_sine[(phase * 2) >> 24] * 2) / 5;
            const int32_t depth = 11 + (s_sine[flutter >> 24] >> 12);   // 3..19, out of 19
            s_buf[i] = (int16_t)(((wave * amp) >> 15) * depth / 19);
            phase += inc;
            flutter += flutter_inc;
        }
        esp_codec_dev_write(s_speaker, s_buf, sizeof(s_buf));
    }
    pa_off();
}

static void queue(tone_kind_t kind, int f0, int f1, int ms)
{
    if (!s_tones) return;
    const tone_t t = {
        .kind = (uint8_t)kind,
        .freq_start = (uint16_t)f0,
        .freq_end = (uint16_t)f1,
        .duration_ms = (uint16_t)ms,
    };
    xQueueSend(s_tones, &t, 0);
}

void audio_chirp(int freq_start_hz, int freq_end_hz, int duration_ms)
{
    queue(TONE_GLIDE, freq_start_hz, freq_end_hz, duration_ms);
}

void audio_beep(int freq_hz, int duration_ms)
{
    queue(TONE_GLIDE, freq_hz, freq_hz, duration_ms);
}

void audio_vibrato(int freq_start_hz, int freq_end_hz, int duration_ms)
{
    queue(TONE_VIBRATO, freq_start_hz, freq_end_hz, duration_ms);
}

void audio_noise(int center_hz, int duration_ms)
{
    queue(TONE_NOISE, center_hz, center_hz, duration_ms);
}

void audio_rest(int duration_ms)
{
    queue(TONE_REST, 0, 0, duration_ms);
}

void audio_purr(bool on)
{
    s_purr = on;
}

void audio_chime(void)
{
    audio_beep(784, 90);   // G5
    audio_beep(1047, 90);  // C6
    audio_beep(1319, 160); // E6
}

// ---------- analysis ----------

static float to_db(float power)
{
    return 10.0f * log10f(power + 1.0f);
}

static int follow(int current, int target, int attack_pct, int release_pct)
{
    const int pct = target > current ? attack_pct : release_pct;
    int step = (target - current) * pct / 100;
    if (step == 0 && target != current) step = target > current ? 1 : -1;  // reach the target exactly
    return current + step;
}

static int scale(float db, float *floor_db, float range_db)
{
    if (*floor_db < 0.0f) *floor_db = db;  // first block
    *floor_db += (db - *floor_db) * (db > *floor_db ? FLOOR_RISE : FLOOR_FALL);
    float v = (db - *floor_db - FLOOR_MARGIN_DB) / range_db;
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    return (int)(v * AUDIO_MAX);
}

static void audio_task(void *arg)
{
    static int16_t samples[FFT_N];
    static uint32_t power[FFT_N / 2];
    float level_floor = -1.0f;
    float band_floor[AUDIO_BANDS];
    int bands[AUDIO_BANDS] = {0};
    int level = 0;
    for (int b = 0; b < AUDIO_BANDS; b++) band_floor[b] = -1.0f;

    int mute_blocks = 0;
    for (;;) {
        tone_t tone;
        if (s_purr) {
            play_purr();
            mute_blocks = MIC_MUTE_BLOCKS;
        }
        if (xQueueReceive(s_tones, &tone, 0) == pdTRUE) {
            play_tones(&tone);
            mute_blocks = MIC_MUTE_BLOCKS;
        }

        if (esp_codec_dev_read(s_mic, samples, sizeof(samples)) != ESP_CODEC_DEV_OK) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        // Right after playback the microphone still hears our own sound:
        // drop those blocks and keep the last values.
        if (mute_blocks > 0) {
            mute_blocks--;
            continue;
        }

        // Loudness: mean square of the block, in dB.
        int64_t sum = 0;
        for (int i = 0; i < FFT_N; i++) sum += (int32_t)samples[i] * samples[i];
        level = follow(level, scale(to_db((float)(sum / FFT_N)), &level_floor, LEVEL_RANGE_DB), 60, 8);
        s_level = level;

        // Spectrum: sum the bins of each band, in dB.
        fft_power_spectrum(samples, power);
        for (int b = 0; b < AUDIO_BANDS; b++) {
            uint64_t acc = 0;
            for (int k = s_band_edge[b]; k < s_band_edge[b + 1]; k++) acc += power[k];
            bands[b] = follow(bands[b], scale(to_db((float)acc), &band_floor[b], BAND_RANGE_DB), 70, 15);
            s_bands[b] = (uint16_t)bands[b];
        }

        // Tonality: how much of the 440 Hz-4.5 kHz power sits in its strongest peak.
        // A whistle puts most of it in 2-3 bins; voice and noise spread it out.
        uint64_t total = 0;
        int peak = TONAL_FIRST_BIN;
        for (int k = TONAL_FIRST_BIN; k <= TONAL_LAST_BIN; k++) {
            total += power[k];
            if (power[k] > power[peak]) peak = k;
        }
        if (peak > TONAL_FIRST_BIN && peak < TONAL_LAST_BIN && total > 0) {
            const uint64_t in_peak = (uint64_t)power[peak - 1] + power[peak] + power[peak + 1];
            s_tonal = (int)(in_peak * 1000 / total);
            // Parabolic interpolation between the bins around the peak.
            const float a = (float)power[peak - 1], b = (float)power[peak], c = (float)power[peak + 1];
            const float den = 2.0f * (2.0f * b - a - c);
            const float off = den > 0.0f ? (c - a) / den : 0.0f;
            s_pitch_hz = (int)((peak + off) * AUDIO_SAMPLE_RATE / FFT_N);
        } else {
            s_tonal = 0;
        }
    }
}

// ---------- public ----------

int audio_get_level(void)
{
    return s_level;
}

void audio_get_bands(uint16_t out[AUDIO_BANDS])
{
    for (int b = 0; b < AUDIO_BANDS; b++) out[b] = s_bands[b];
}

void audio_get_frame(audio_frame_t *out)
{
    out->level = s_level;
    audio_get_bands(out->bands);
    out->tonal = s_tonal;
    out->pitch_hz = s_pitch_hz;
}

esp_err_t audio_init(void)
{
    pa_init();
    fft_init();
    for (int i = 0; i < 256; i++) s_sine[i] = (int16_t)lrintf(sinf(2.0f * (float)M_PI * i / 256) * 32767.0f);

    // Log-spaced band edges, each band at least one bin wide.
    for (int b = 0; b <= AUDIO_BANDS; b++) {
        int e = (int)lrintf(FIRST_BIN * powf((float)LAST_BIN / FIRST_BIN, (float)b / AUDIO_BANDS));
        if (b > 0 && e <= s_band_edge[b - 1]) e = s_band_edge[b - 1] + 1;
        s_band_edge[b] = (uint8_t)e;
    }

    ESP_RETURN_ON_ERROR(codec_init(), TAG, "codec");
    s_tones = xQueueCreate(16, sizeof(tone_t));
    if (!s_tones) return ESP_ERR_NO_MEM;
    if (xTaskCreate(audio_task, "audio", 4096, NULL, 6, NULL) != pdPASS) return ESP_ERR_NO_MEM;
    ESP_LOGI(TAG, "ES8311 ready, %d Hz, %d bands", AUDIO_SAMPLE_RATE, AUDIO_BANDS);
    return ESP_OK;
}
