#pragma once

#include <stdint.h>

#include "esp_err.h"
#include "hearing.h"
#include "ui.h"

void console_init(void);

void console_emit_mood_event(const char *from, const char *to);
void console_emit_scene_event(const char *name);
void console_on_audio_frame(uint32_t now_ms, const hearing_t *h, const audio_frame_t *frame);

void console_load_audio_cfg(ui_audio_cfg_t *cfg);
esp_err_t console_save_audio_cfg(const ui_audio_cfg_t *cfg);
esp_err_t console_reset_audio_cfg(ui_audio_cfg_t *cfg);
