// Standalone Spotify Web API poller (OAuth2 PKCE refresh + currently-playing).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct {
    bool configured;
    bool has_token;
    int last_http_status;
    uint32_t polls_ok;
    uint32_t last_poll_ms;
    char client_id[48];
    char last_error[48];
} spotify_status_t;

esp_err_t spotify_init(void);
esp_err_t spotify_set_auth(const char *client_id, const char *refresh_token);
esp_err_t spotify_clear_auth(void);
void spotify_trigger_poll(void);
void spotify_get_status(spotify_status_t *out);
