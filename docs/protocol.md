# Console Protocol (`@` Framing)

`round-widget` shares its USB Serial/JTAG port (`115200` baud by default, CDC-ACM) between human-readable ESP-IDF logs and a line-based control protocol.

## Framing

- **Commands (PC -> ESP32)**: plain text, one command per line (`\n` or `\r\n`).
  - An optional correlation ID `@<id> ` may prefix any command (e.g. `@c1 status`). The firmware echoes `<id>` in `@OK`, `@ERR`, `@SCR_BEGIN`, and `@SCR_END`.
- **Responses & Streams (ESP32 -> PC)**: every protocol frame starts with `@` so parsers can cleanly separate them from interleaved ESP-IDF log lines:
  - `@OK [id] <json>`
  - `@ERR [id] {"code":"...","msg":"..."}`
  - `@EVT {"t":<ms>,"type":"mood","from":"...","to":"..."}` or `{"t":<ms>,"type":"scene","name":"..."}`
  - `@AUD t=<ms> lvl=<0..1000> avg=<0..1000> cls=<kind> pitch=<hz> cent=<0..1000> ton=<0..1000> ang=<0..359> glow=<0..1000> b=<b0>,...,<b23>`
  - `@SCR_BEGIN [id] {"w":240,"h":240,"fmt":"rgb565le"}`
  - `@SCR_STRIP x=<x> y=<y> w=<w> h=<h> crc=<hex4> d=<base64>`
  - `@SCR_END [id] {"strips":<n>,"ms":<ms>}`

## Commands

| Command | Description |
|---|---|
| `help` | Print command summary and return `@OK` |
| `ping` | Health check with `uptime_ms` |
| `status` | Snapshot of face, mood, world, LED override, audio metrics, free heap |
| `time HH:MM[:SS]` | Set local time |
| `weather clear\|rain\|cold\|hot\|storm` | Set weather |
| `net none\|up\|down` | Set Wi-Fi status |
| `wifi status \| set <ssid> [password] \| clear` | Inspect, save to NVS, or erase Wi-Fi STA credentials |
| `spotify status \| auth <client_id> <refresh_token> \| poll \| clear` | Inspect, provision OAuth2 PKCE tokens to NVS, force poll, or clear Spotify sync |
| `music status \| play <track\|podcast> <title> <artist> [dur_s] [prog_s] [#RRGGBB] \| pause \| off` | Inspect or override Now Playing state (`off` clears override and resumes Spotify polling) |
| `sneeze \| yawn \| clock \| sleep \| wink` | Play a companion scene (alias: `scene <name>`) |
| `face [next\|prev\|<name>\|<index>]` | Switch face (`0..7`: `companion`, `halo`, `eye`, `clock`, `spectrum`, `orbits`, `orb`, `music`) |
| `btn click\|double\|hold [ms]\|hold_start\|hold_end\|long` | Simulate button input |
| `audio snap` | One-shot audio snapshot with all 24 bands |
| `audio stream on [hz]\|off` | Toggle continuous `@AUD` frames (`1..25` Hz, default `10`) |
| `audio cfg get` | Read all 18 hearing & dance thresholds |
| `audio cfg set <k> <v> [...]` | Update thresholds live (clamped to safe ranges) |
| `audio cfg save` | Persist current thresholds to NVS (`rw_audio` namespace) |
| `audio cfg reset` | Erase NVS overrides and restore compile-time defaults |
| `led auto\|off\|<#RRGGBB>\|<r> <g> <b>` | Override or restore the WS2812B LEDs |
| `sfx chirp\|vibrato\|noise\|purr\|beep\|chime [...]` | Trigger speaker test sounds |
| `screen [dump]` | Stream the 240×240 RGB565LE frame strip-by-strip from LVGL `flush_cb` |

## Audio Config Keys & NVS Mapping

All thresholds are stored as `u16` in NVS namespace `rw_audio`:

| Config key | NVS key | Default | Description |
|---|---|---|---|
| `quiet` | `quiet` | `70` | Silence level threshold (`0..1000`) |
| `onset_level` | `onset_lvl` | `250` | Minimum level for onset (`0..1000`) |
| `onset_jump` | `onset_jump` | `200` | Minimum jump above avg for onset (`0..1000`) |
| `onset_gap_ms` | `onset_gap` | `180` | Minimum ms between onsets (`50..2000`) |
| `knock_bands` | `knock_bands` | `12` | Lit bands required for broadband knock (`1..24`) |
| `knock_band_min` | `knock_min` | `250` | Per-band threshold for knock (`0..1000`) |
| `whistle_tonal` | `whistle_ton` | `550` | Minimum tonality for whistle (`100..1000`) |
| `whistle_level` | `whistle_lvl` | `150` | Minimum level for whistle (`0..1000`) |
| `whistle_lo_hz` | `whistle_lo` | `400` | Minimum whistle frequency (`100..6000`) |
| `whistle_hi_hz` | `whistle_hi` | `4500` | Maximum whistle frequency (`200..7500`) |
| `voice_mod_pct` | `voice_mod` | `32` | Level modulation % for voice (`5..200`) |
| `voice_cent_lo` | `voice_clo` | `120` | Minimum voice centroid (`0..1000`) |
| `voice_cent_hi` | `voice_chi` | `620` | Maximum voice centroid (`0..1000`) |
| `beat_window_ms` | `beat_win` | `4200` | Regular-beat lookback window ms (`1000..10000`) |
| `beat_min` | `beat_min` | `5` | Minimum beats in window (`2..8`) |
| `dance_onsets` | `dance_onsets` | `5` | Onsets required to start dancing (`2..8`) |
| `dance_window_ms` | `dance_win` | `6000` | Dance onset lookback window ms (`1500..15000`) |
| `dance_min_avg` | `dance_avg` | `90` | Minimum average level to dance (`0..1000`) |

## Strip Screen Capture

To fit comfortably within the ESP32-C3's ~115 KB free RAM (no full-screen 115,200-byte framebuffer), `screen` temporarily hooks LVGL's `flush_cb`, invalidates the active screen, and forces a synchronous `lv_refr_now()`. Each 24-line render strip is transmitted in 2-row (`960`-byte) chunks encoded in Base64 with a CRC-16/CCITT-FALSE (`0x1021` / `0xFFFF`) checksum, using a single static `1440`-byte line buffer.
