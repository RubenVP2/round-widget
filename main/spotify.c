#include "spotify.h"

#include <stdio.h>
#include <string.h>

#include "esp_check.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "spotify_parse.h"
#include "wifi_net.h"
#include "world.h"

static const char *TAG = "spotify";

#define NVS_NS_SPOTIFY      "rw_spotify"
#define SPOTIFY_TOKEN_URL   "https://accounts.spotify.com/api/token"
#define SPOTIFY_PLAYER_URL  "https://api.spotify.com/v1/me/player/currently-playing?additional_types=track,episode&market=from_token"

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t s_task;

static char s_client_id[48];
static char s_refresh_token[384];
static char s_access_token[512];
static int64_t s_token_expires_s;
static bool s_auth_dirty;

static spotify_status_t s_status;
static spotify_track_parser_t s_parser;
static spotify_token_resp_t s_tok_resp;
static char s_http_buf[1280];

static int64_t now_s(void)
{
    return esp_timer_get_time() / 1000000LL;
}

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

static void set_error(int http_status, const char *msg)
{
    portENTER_CRITICAL(&s_lock);
    if (http_status >= 0) s_status.last_http_status = http_status;
    snprintf(s_status.last_error, sizeof(s_status.last_error), "%s", msg ? msg : "");
    portEXIT_CRITICAL(&s_lock);
}

static void url_encode(const char *src, char *dst, size_t dst_sz)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t pos = 0;
    for (const unsigned char *s = (const unsigned char *)src; *s && pos + 4 < dst_sz; s++) {
        const unsigned char c = *s;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            dst[pos++] = (char)c;
        } else {
            dst[pos++] = '%';
            dst[pos++] = hex[c >> 4];
            dst[pos++] = hex[c & 0x0F];
        }
    }
    if (dst_sz > 0) dst[pos] = '\0';
}

static void load_nvs_auth(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS_SPOTIFY, NVS_READONLY, &h) != ESP_OK) return;
    char cid[48] = {0};
    char rtok[384] = {0};
    size_t l1 = sizeof(cid), l2 = sizeof(rtok);
    const esp_err_t e1 = nvs_get_str(h, "client_id", cid, &l1);
    const esp_err_t e2 = nvs_get_str(h, "refresh", rtok, &l2);
    nvs_close(h);

    if (e1 == ESP_OK && e2 == ESP_OK && cid[0] && rtok[0]) {
        portENTER_CRITICAL(&s_lock);
        snprintf(s_client_id, sizeof(s_client_id), "%s", cid);
        snprintf(s_refresh_token, sizeof(s_refresh_token), "%s", rtok);
        s_status.configured = true;
        snprintf(s_status.client_id, sizeof(s_status.client_id), "%s", cid);
        portEXIT_CRITICAL(&s_lock);
        ESP_LOGI(TAG, "loaded credentials for client_id %.8s...", cid);
    }
}

static void save_refresh_token(const char *new_refresh)
{
    if (!new_refresh || !new_refresh[0]) return;
    nvs_handle_t h;
    if (nvs_open(NVS_NS_SPOTIFY, NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_set_str(h, "refresh", new_refresh) == ESP_OK) nvs_commit(h);
        nvs_close(h);
    }
    portENTER_CRITICAL(&s_lock);
    snprintf(s_refresh_token, sizeof(s_refresh_token), "%s", new_refresh);
    portEXIT_CRITICAL(&s_lock);
}

static bool refresh_access_token(void)
{
    char cid[48], rtok[384];
    portENTER_CRITICAL(&s_lock);
    snprintf(cid, sizeof(cid), "%s", s_client_id);
    snprintf(rtok, sizeof(rtok), "%s", s_refresh_token);
    portEXIT_CRITICAL(&s_lock);

    if (!cid[0] || !rtok[0]) return false;

    char enc_cid[144], enc_rtok[768];
    url_encode(cid, enc_cid, sizeof(enc_cid));
    url_encode(rtok, enc_rtok, sizeof(enc_rtok));

    const int body_len = snprintf(s_http_buf, sizeof(s_http_buf),
                                  "grant_type=refresh_token&refresh_token=%s&client_id=%s",
                                  enc_rtok, enc_cid);
    if (body_len <= 0 || body_len >= (int)sizeof(s_http_buf)) {
        set_error(0, "token_body_overflow");
        return false;
    }

    const esp_http_client_config_t cfg = {
        .url = SPOTIFY_TOKEN_URL,
        .method = HTTP_METHOD_POST,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 10000,
        .buffer_size = 1024,
        .buffer_size_tx = 1024,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        set_error(0, "http_init_failed");
        return false;
    }

    esp_http_client_set_header(client, "Content-Type", "application/x-www-form-urlencoded");
    esp_http_client_set_header(client, "Connection", "close");

    bool ok = false;
    esp_err_t err = esp_http_client_open(client, body_len);
    if (err == ESP_OK) {
        const int wr = esp_http_client_write(client, s_http_buf, body_len);
        if (wr == body_len && esp_http_client_fetch_headers(client) >= 0) {
            const int status = esp_http_client_get_status_code(client);
            size_t total = 0;
            for (;;) {
                const int space = (int)sizeof(s_http_buf) - 1 - (int)total;
                if (space <= 0) break;
                const int rd = esp_http_client_read(client, s_http_buf + total, space);
                if (rd <= 0) break;
                total += (size_t)rd;
            }
            s_http_buf[total] = '\0';

            if (status == 200 && spotify_token_parse(s_http_buf, total, &s_tok_resp)) {
                portENTER_CRITICAL(&s_lock);
                snprintf(s_access_token, sizeof(s_access_token), "%s", s_tok_resp.access_token);
                s_token_expires_s = now_s() + (int64_t)s_tok_resp.expires_in;
                s_status.has_token = true;
                s_status.last_http_status = 200;
                s_status.last_error[0] = '\0';
                portEXIT_CRITICAL(&s_lock);

                if (s_tok_resp.refresh_token[0] && strcmp(s_tok_resp.refresh_token, rtok) != 0) {
                    save_refresh_token(s_tok_resp.refresh_token);
                }
                ok = true;
                ESP_LOGI(TAG, "token refreshed (expires in %lus)", (unsigned long)s_tok_resp.expires_in);
            } else {
                char msg[48];
                snprintf(msg, sizeof(msg), "token_http_%d", status);
                set_error(status, msg);
                ESP_LOGW(TAG, "token refresh failed: HTTP %d", status);
            }
        } else {
            set_error(0, "token_io_err");
        }
    } else {
        set_error(0, "token_conn_err");
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return ok;
}

static void drop_api_client(esp_http_client_handle_t *client)
{
    if (*client) {
        esp_http_client_close(*client);
        esp_http_client_cleanup(*client);
        *client = NULL;
    }
}

static int poll_currently_playing(esp_http_client_handle_t *client_ptr, uint32_t *next_delay_ms)
{
    if (!*client_ptr) {
        const esp_http_client_config_t cfg = {
            .url = SPOTIFY_PLAYER_URL,
            .method = HTTP_METHOD_GET,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .timeout_ms = 10000,
            .buffer_size = 1024,
            .buffer_size_tx = 1024,
            .keep_alive_enable = true,
        };
        *client_ptr = esp_http_client_init(&cfg);
        if (!*client_ptr) {
            set_error(0, "api_init_failed");
            *next_delay_ms = 10000;
            return -1;
        }
    }

    char auth_hdr[528];
    portENTER_CRITICAL(&s_lock);
    snprintf(auth_hdr, sizeof(auth_hdr), "Bearer %s", s_access_token);
    portEXIT_CRITICAL(&s_lock);

    esp_http_client_set_header(*client_ptr, "Authorization", auth_hdr);
    esp_http_client_set_header(*client_ptr, "Accept", "application/json");

    esp_err_t err = esp_http_client_open(*client_ptr, 0);
    if (err != ESP_OK) {
        drop_api_client(client_ptr);
        *next_delay_ms = 10000;
        set_error(0, "api_open_err");
        return -1;
    }

    if (esp_http_client_fetch_headers(*client_ptr) < 0) {
        drop_api_client(client_ptr);
        *next_delay_ms = 10000;
        set_error(0, "api_hdr_err");
        return -1;
    }

    const int status = esp_http_client_get_status_code(*client_ptr);
    if (status == 204) {
        int flushed = 0;
        esp_http_client_flush_response(*client_ptr, &flushed);
        world_clear_music(false);
        portENTER_CRITICAL(&s_lock);
        s_status.last_http_status = 204;
        s_status.polls_ok++;
        s_status.last_poll_ms = now_ms();
        s_status.last_error[0] = '\0';
        portEXIT_CRITICAL(&s_lock);
        *next_delay_ms = 8000;
        return 204;
    }

    if (status == 200) {
        spotify_track_parse_init(&s_parser);
        bool read_err = false;
        for (;;) {
            const int rd = esp_http_client_read(*client_ptr, s_http_buf, 512);
            if (rd < 0) {
                read_err = true;
                break;
            }
            if (rd == 0) break;
            spotify_track_parse_feed(&s_parser, s_http_buf, (size_t)rd);
        }
        if (read_err) {
            drop_api_client(client_ptr);
            set_error(200, "api_read_err");
            *next_delay_ms = 8000;
            return -1;
        }

        spotify_playback_t pb;
        if (spotify_track_parse_finish(&s_parser, &pb) && !pb.is_ad) {
            const pet_music_state_t st = pb.is_playing
                ? (pb.is_episode ? MUSIC_PODCAST : MUSIC_TRACK)
                : MUSIC_PAUSED;
            world_set_music(st, pb.id, pb.title, pb.artist, pb.duration_ms, pb.progress_ms, 0, false);
            *next_delay_ms = pb.is_playing ? 4000 : 6000;
        } else {
            world_clear_music(false);
            *next_delay_ms = 6000;
        }

        static bool logged_heap;
        if (!logged_heap) {
            logged_heap = true;
            ESP_LOGI(TAG, "first poll ok, free heap %u", (unsigned)esp_get_free_heap_size());
        }

        portENTER_CRITICAL(&s_lock);
        s_status.last_http_status = 200;
        s_status.polls_ok++;
        s_status.last_poll_ms = now_ms();
        s_status.last_error[0] = '\0';
        portEXIT_CRITICAL(&s_lock);
        return 200;
    }

    int flushed = 0;
    esp_http_client_flush_response(*client_ptr, &flushed);

    if (status == 401) {
        portENTER_CRITICAL(&s_lock);
        s_access_token[0] = '\0';
        s_token_expires_s = 0;
        s_status.has_token = false;
        portEXIT_CRITICAL(&s_lock);
        set_error(401, "token_expired");
        *next_delay_ms = 500;
        return 401;
    }

    if (status == 429) {
        set_error(429, "rate_limited");
        *next_delay_ms = 15000;
        return 429;
    }

    char msg[48];
    snprintf(msg, sizeof(msg), "api_http_%d", status);
    set_error(status, msg);
    drop_api_client(client_ptr);
    *next_delay_ms = 10000;
    return status;
}

static void spotify_task(void *arg)
{
    (void)arg;
    esp_http_client_handle_t api_client = NULL;

    for (;;) {
        bool configured = false;
        bool need_refresh = false;
        bool auth_dirty = false;

        portENTER_CRITICAL(&s_lock);
        configured = s_status.configured;
        auth_dirty = s_auth_dirty;
        s_auth_dirty = false;
        need_refresh = (s_access_token[0] == '\0') || (now_s() + 60 >= s_token_expires_s);
        portEXIT_CRITICAL(&s_lock);

        if (auth_dirty || !configured || !wifi_net_is_connected()) {
            drop_api_client(&api_client);
        }

        uint32_t delay_ms = 3000;
        if (!configured) {
            delay_ms = 5000;
        } else if (!wifi_net_is_connected()) {
            delay_ms = 2000;
        } else if (world_music_is_manual()) {
            delay_ms = 3000;
        } else {
            if (need_refresh) {
                drop_api_client(&api_client);
                if (!refresh_access_token()) {
                    delay_ms = 12000;
                    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(delay_ms));
                    continue;
                }
            }
            const int rc = poll_currently_playing(&api_client, &delay_ms);
            if (rc < 0 && api_client == NULL) {
                // Retry once immediately in case keep-alive socket was closed by peer.
                poll_currently_playing(&api_client, &delay_ms);
            }
        }

        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(delay_ms));
    }
}

esp_err_t spotify_init(void)
{
    load_nvs_auth();
    if (xTaskCreate(spotify_task, "spotify", 6144, NULL, 1, &s_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t spotify_set_auth(const char *client_id, const char *refresh_token)
{
    if (!client_id || !client_id[0] || strlen(client_id) >= sizeof(s_client_id)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!refresh_token || !refresh_token[0] || strlen(refresh_token) >= sizeof(s_refresh_token)) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NS_SPOTIFY, NVS_READWRITE, &h), TAG, "nvs open");
    esp_err_t err = nvs_set_str(h, "client_id", client_id);
    if (err == ESP_OK) err = nvs_set_str(h, "refresh", refresh_token);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) return err;

    portENTER_CRITICAL(&s_lock);
    snprintf(s_client_id, sizeof(s_client_id), "%s", client_id);
    snprintf(s_refresh_token, sizeof(s_refresh_token), "%s", refresh_token);
    s_access_token[0] = '\0';
    s_token_expires_s = 0;
    s_auth_dirty = true;
    s_status.configured = true;
    s_status.has_token = false;
    s_status.last_http_status = 0;
    s_status.last_error[0] = '\0';
    snprintf(s_status.client_id, sizeof(s_status.client_id), "%s", client_id);
    portEXIT_CRITICAL(&s_lock);

    if (s_task) xTaskNotifyGive(s_task);
    return ESP_OK;
}

esp_err_t spotify_clear_auth(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS_SPOTIFY, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }

    portENTER_CRITICAL(&s_lock);
    memset(s_client_id, 0, sizeof(s_client_id));
    memset(s_refresh_token, 0, sizeof(s_refresh_token));
    memset(s_access_token, 0, sizeof(s_access_token));
    s_token_expires_s = 0;
    s_auth_dirty = true;
    memset(&s_status, 0, sizeof(s_status));
    portEXIT_CRITICAL(&s_lock);

    world_clear_music(false);
    if (s_task) xTaskNotifyGive(s_task);
    return ESP_OK;
}

void spotify_trigger_poll(void)
{
    if (s_task) xTaskNotifyGive(s_task);
}

void spotify_get_status(spotify_status_t *out)
{
    if (!out) return;
    portENTER_CRITICAL(&s_lock);
    *out = s_status;
    portEXIT_CRITICAL(&s_lock);
}
