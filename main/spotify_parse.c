#include "spotify_parse.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

// ---------- text normalization ----------

static void copy_trunc(char *dst, size_t dst_size, const char *src)
{
    if (!dst || dst_size == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0;
    while (src[i] && i + 1 < dst_size) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void append_ascii(char *dst, size_t dst_size, size_t *pos, char ch)
{
    if (*pos + 1 >= dst_size) return;
    dst[(*pos)++] = ch;
}

static void append_str(char *dst, size_t dst_size, size_t *pos, const char *s)
{
    while (*s) append_ascii(dst, dst_size, pos, *s++);
}

static const char *fold_codepoint(uint32_t cp)
{
    if (cp >= 0x20 && cp <= 0x7E) return NULL;  // handled directly
    switch (cp) {
    // Uppercase Latin-1 / Latin Extended-A
    case 0x00C0: case 0x00C1: case 0x00C2: case 0x00C3: case 0x00C4: case 0x00C5: return "A";
    case 0x00C6: return "AE";
    case 0x00C7: return "C";
    case 0x00C8: case 0x00C9: case 0x00CA: case 0x00CB: return "E";
    case 0x00CC: case 0x00CD: case 0x00CE: case 0x00CF: return "I";
    case 0x00D0: return "D";
    case 0x00D1: return "N";
    case 0x00D2: case 0x00D3: case 0x00D4: case 0x00D5: case 0x00D6: case 0x00D8: return "O";
    case 0x00D9: case 0x00DA: case 0x00DB: case 0x00DC: return "U";
    case 0x00DD: case 0x0178: return "Y";
    case 0x0152: return "OE";
    // Lowercase Latin-1 / Latin Extended-A
    case 0x00DF: return "ss";
    case 0x00E0: case 0x00E1: case 0x00E2: case 0x00E3: case 0x00E4: case 0x00E5: return "a";
    case 0x00E6: return "ae";
    case 0x00E7: return "c";
    case 0x00E8: case 0x00E9: case 0x00EA: case 0x00EB: return "e";
    case 0x00EC: case 0x00ED: case 0x00EE: case 0x00EF: return "i";
    case 0x00F0: return "d";
    case 0x00F1: return "n";
    case 0x00F2: case 0x00F3: case 0x00F4: case 0x00F5: case 0x00F6: case 0x00F8: return "o";
    case 0x00F9: case 0x00FA: case 0x00FB: case 0x00FC: return "u";
    case 0x00FD: case 0x00FF: return "y";
    case 0x0153: return "oe";
    // Typographic punctuation
    case 0x00A0: return " ";
    case 0x00AB: case 0x00BB: case 0x201C: case 0x201D: case 0x201E: return "\"";
    case 0x2018: case 0x2019: case 0x201A: case 0x2032: return "'";
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2212: return "-";
    case 0x2026: return "...";
    case 0x2022: case 0x00B7: return "*";
    case 0x00D7: return "x";
    default: return "";
    }
}

void spotify_normalize_text(const char *src, char *dst, size_t dst_size)
{
    if (!dst || dst_size == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }

    size_t pos = 0;
    const unsigned char *s = (const unsigned char *)src;
    while (*s && pos + 1 < dst_size) {
        const unsigned char c = *s;
        if (c < 0x80) {
            if (c >= 0x20 && c <= 0x7E) {
                append_ascii(dst, dst_size, &pos, (char)c);
            } else if (c == '\t' || c == '\n' || c == '\r') {
                if (pos > 0 && dst[pos - 1] != ' ') append_ascii(dst, dst_size, &pos, ' ');
            }
            s++;
            continue;
        }

        uint32_t cp = 0;
        int extra = 0;
        if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F;
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F;
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07;
            extra = 3;
        } else {
            s++;
            continue;
        }

        bool valid = true;
        for (int i = 1; i <= extra; i++) {
            if ((s[i] & 0xC0) != 0x80) {
                valid = false;
                break;
            }
            cp = (cp << 6) | (s[i] & 0x3F);
        }
        if (!valid) {
            s++;
            continue;
        }
        s += 1 + extra;

        const char *rep = fold_codepoint(cp);
        if (rep && *rep) append_str(dst, dst_size, &pos, rep);
    }

    while (pos > 0 && dst[pos - 1] == ' ') pos--;
    dst[pos] = '\0';
}

// ---------- color palette ----------

uint32_t spotify_pick_color(const char *seed, bool is_podcast)
{
    static const uint32_t k_track_colors[] = {
        0x1db954, 0x3fe6ff, 0xff4f8b, 0xff6b4a,
        0xffb703, 0xa855f7, 0x7ae582, 0x38bdf8,
        0xfb7185, 0xffd166, 0x2dd4bf, 0x818cf8,
    };
    static const uint32_t k_podcast_colors[] = {
        0xffb703, 0xf59e0b, 0xc084fc, 0x60a5fa,
    };

    const char *s = (seed && *seed) ? seed : "spotify";
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    if (is_podcast) {
        return k_podcast_colors[h % (sizeof(k_podcast_colors) / sizeof(k_podcast_colors[0]))];
    }
    return k_track_colors[h % (sizeof(k_track_colors) / sizeof(k_track_colors[0]))];
}

// ---------- streaming JSON lexer & playback parser ----------

typedef enum {
    ST_VAL = 0,
    ST_OBJ_KEY_OR_END,
    ST_OBJ_COLON,
    ST_AFTER_VAL,
    ST_STR,
    ST_PRIM,
} sp_state_t;

typedef enum {
    FRAME_OBJ = 0,
    FRAME_ARR = 1,
} sp_frame_type_t;

typedef enum {
    PATH_ROOT = 0,
    PATH_ITEM,
    PATH_ITEM_ARTISTS,
    PATH_ITEM_ARTIST_OBJ,
    PATH_ITEM_SHOW,
    PATH_IGNORE,
} sp_path_t;

typedef enum {
    KEY_NONE = 0,
    KEY_IS_PLAYING,
    KEY_PROGRESS_MS,
    KEY_CURRENTLY_PLAYING_TYPE,
    KEY_ITEM,
    KEY_ID,
    KEY_NAME,
    KEY_DURATION_MS,
    KEY_ARTISTS,
    KEY_SHOW,
} sp_key_t;

static uint8_t current_path(const spotify_track_parser_t *p)
{
    if (p->overflow_depth > 0) return PATH_IGNORE;
    if (p->depth <= 0) return PATH_ROOT;
    return p->stack[p->depth - 1].path;
}

static uint8_t current_type(const spotify_track_parser_t *p)
{
    if (p->depth <= 0) return FRAME_OBJ;
    return p->stack[p->depth - 1].type;
}

static void push_container(spotify_track_parser_t *p, uint8_t type, uint8_t path)
{
    if (p->depth >= SP_MAX_DEPTH || p->overflow_depth > 0) {
        p->overflow_depth++;
        return;
    }
    p->stack[p->depth++] = (sp_frame_t){.type = type, .path = path};
}

static bool pop_container(spotify_track_parser_t *p, uint8_t expected_type)
{
    if (p->overflow_depth > 0) {
        p->overflow_depth--;
        return true;
    }
    if (p->depth <= 0 || p->stack[p->depth - 1].type != expected_type) {
        p->error = true;
        return false;
    }
    p->depth--;
    return true;
}

static void str_push_byte(spotify_track_parser_t *p, char ch)
{
    if (!p->str_capture) return;
    if (p->str_len + 1 < sizeof(p->str_buf)) {
        p->str_buf[p->str_len++] = ch;
    }
}

static void str_push_utf8(spotify_track_parser_t *p, uint32_t cp)
{
    if (!p->str_capture) return;
    if (cp < 0x80) {
        str_push_byte(p, (char)cp);
    } else if (cp < 0x800) {
        str_push_byte(p, (char)(0xC0 | (cp >> 6)));
        str_push_byte(p, (char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        str_push_byte(p, (char)(0xE0 | (cp >> 12)));
        str_push_byte(p, (char)(0x80 | ((cp >> 6) & 0x3F)));
        str_push_byte(p, (char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        str_push_byte(p, (char)(0xF0 | (cp >> 18)));
        str_push_byte(p, (char)(0x80 | ((cp >> 12) & 0x3F)));
        str_push_byte(p, (char)(0x80 | ((cp >> 6) & 0x3F)));
        str_push_byte(p, (char)(0x80 | (cp & 0x3F)));
    }
}

static bool should_capture_value_str(const spotify_track_parser_t *p)
{
    const uint8_t path = current_path(p);
    if (p->overflow_depth > 0 || current_type(p) != FRAME_OBJ) return false;
    if (path == PATH_ROOT && p->cur_key == KEY_CURRENTLY_PLAYING_TYPE) return true;
    if (path == PATH_ITEM && (p->cur_key == KEY_ID || p->cur_key == KEY_NAME)) return true;
    if (path == PATH_ITEM_ARTIST_OBJ && p->cur_key == KEY_NAME) return true;
    if (path == PATH_ITEM_SHOW && p->cur_key == KEY_NAME) return true;
    return false;
}

static sp_key_t match_key(const char *s, uint8_t path)
{
    if (path == PATH_ROOT) {
        if (strcmp(s, "is_playing") == 0) return KEY_IS_PLAYING;
        if (strcmp(s, "progress_ms") == 0) return KEY_PROGRESS_MS;
        if (strcmp(s, "currently_playing_type") == 0) return KEY_CURRENTLY_PLAYING_TYPE;
        if (strcmp(s, "item") == 0) return KEY_ITEM;
    } else if (path == PATH_ITEM) {
        if (strcmp(s, "id") == 0) return KEY_ID;
        if (strcmp(s, "name") == 0) return KEY_NAME;
        if (strcmp(s, "duration_ms") == 0) return KEY_DURATION_MS;
        if (strcmp(s, "artists") == 0) return KEY_ARTISTS;
        if (strcmp(s, "show") == 0) return KEY_SHOW;
    } else if (path == PATH_ITEM_ARTIST_OBJ || path == PATH_ITEM_SHOW) {
        if (strcmp(s, "name") == 0) return KEY_NAME;
    }
    return KEY_NONE;
}

static void on_string_end(spotify_track_parser_t *p)
{
    p->str_buf[p->str_len] = '\0';
    if (p->str_is_key) {
        p->cur_key = (uint8_t)match_key(p->str_buf, current_path(p));
        p->state = ST_OBJ_COLON;
        return;
    }

    if (p->str_capture && p->overflow_depth == 0 && current_type(p) == FRAME_OBJ) {
        const uint8_t path = current_path(p);
        if (path == PATH_ROOT && p->cur_key == KEY_CURRENTLY_PLAYING_TYPE) {
            p->pb.is_episode = (strcmp(p->str_buf, "episode") == 0);
            p->pb.is_ad = (strcmp(p->str_buf, "ad") == 0);
        } else if (path == PATH_ITEM) {
            if (p->cur_key == KEY_ID) {
                copy_trunc(p->pb.id, sizeof(p->pb.id), p->str_buf);
            } else if (p->cur_key == KEY_NAME) {
                spotify_normalize_text(p->str_buf, p->pb.title, sizeof(p->pb.title));
            }
        } else if (path == PATH_ITEM_ARTIST_OBJ && p->cur_key == KEY_NAME) {
            if (p->artist_count < 2) {
                char norm[SPOTIFY_ARTIST_MAX];
                spotify_normalize_text(p->str_buf, norm, sizeof(norm));
                if (norm[0]) {
                    if (p->pb.artist[0] == '\0') {
                        copy_trunc(p->pb.artist, sizeof(p->pb.artist), norm);
                    } else {
                        const size_t used = strlen(p->pb.artist);
                        if (used + 3 < sizeof(p->pb.artist)) {
                            p->pb.artist[used] = ',';
                            p->pb.artist[used + 1] = ' ';
                            copy_trunc(p->pb.artist + used + 2, sizeof(p->pb.artist) - used - 2, norm);
                        }
                    }
                    p->artist_count++;
                }
            }
        } else if (path == PATH_ITEM_SHOW && p->cur_key == KEY_NAME) {
            spotify_normalize_text(p->str_buf, p->show_name, sizeof(p->show_name));
        }
    }

    p->cur_key = KEY_NONE;
    p->state = ST_AFTER_VAL;
}

static bool parse_u32(const char *s, uint32_t *out)
{
    if (!s || !isdigit((unsigned char)*s)) return false;
    uint32_t v = 0;
    while (isdigit((unsigned char)*s)) {
        const uint32_t d = (uint32_t)(*s - '0');
        if (v > (UINT32_MAX - d) / 10u) {
            v = UINT32_MAX;
        } else {
            v = v * 10u + d;
        }
        s++;
    }
    *out = v;
    return true;
}

static void on_prim_end(spotify_track_parser_t *p)
{
    p->prim_buf[p->prim_len] = '\0';
    if (p->overflow_depth == 0 && current_type(p) == FRAME_OBJ) {
        const uint8_t path = current_path(p);
        if (path == PATH_ROOT) {
            if (p->cur_key == KEY_IS_PLAYING) {
                p->pb.is_playing = (strcmp(p->prim_buf, "true") == 0);
            } else if (p->cur_key == KEY_PROGRESS_MS) {
                parse_u32(p->prim_buf, &p->pb.progress_ms);
            }
        } else if (path == PATH_ITEM && p->cur_key == KEY_DURATION_MS) {
            parse_u32(p->prim_buf, &p->pb.duration_ms);
        }
    }
    p->cur_key = KEY_NONE;
    p->state = ST_AFTER_VAL;
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void start_string(spotify_track_parser_t *p, bool is_key)
{
    p->state = ST_STR;
    p->str_is_key = is_key;
    p->str_capture = is_key ? (current_path(p) != PATH_IGNORE) : should_capture_value_str(p);
    p->str_len = 0;
    p->str_escape = false;
    p->str_u_rem = 0;
    p->str_u_val = 0;
    p->str_hi_surrogate = 0;
}

void spotify_track_parse_init(spotify_track_parser_t *p)
{
    memset(p, 0, sizeof(*p));
    p->state = ST_VAL;
}

void spotify_track_parse_feed(spotify_track_parser_t *p, const char *chunk, size_t len)
{
    if (!p || !chunk || p->error) return;

    for (size_t i = 0; i < len && !p->error; i++) {
        const char c = chunk[i];

        if (p->state == ST_STR) {
            if (p->str_u_rem > 0) {
                const int hv = hex_val(c);
                if (hv < 0) {
                    p->error = true;
                    return;
                }
                p->str_u_val = (uint16_t)((p->str_u_val << 4) | (uint16_t)hv);
                p->str_u_rem--;
                if (p->str_u_rem == 0) {
                    const uint16_t u = p->str_u_val;
                    if (u >= 0xD800 && u <= 0xDBFF) {
                        p->str_hi_surrogate = u;
                    } else if (u >= 0xDC00 && u <= 0xDFFF && p->str_hi_surrogate != 0) {
                        const uint32_t cp = 0x10000u + (((uint32_t)p->str_hi_surrogate - 0xD800u) << 10) +
                                            ((uint32_t)u - 0xDC00u);
                        p->str_hi_surrogate = 0;
                        str_push_utf8(p, cp);
                    } else {
                        p->str_hi_surrogate = 0;
                        str_push_utf8(p, u);
                    }
                }
                continue;
            }
            if (p->str_escape) {
                p->str_escape = false;
                if (c == 'u') {
                    p->str_u_rem = 4;
                    p->str_u_val = 0;
                    continue;
                }
                p->str_hi_surrogate = 0;
                switch (c) {
                case '"':  str_push_byte(p, '"'); break;
                case '\\': str_push_byte(p, '\\'); break;
                case '/':  str_push_byte(p, '/'); break;
                case 'b':  str_push_byte(p, ' '); break;
                case 'f':  str_push_byte(p, ' '); break;
                case 'n':  str_push_byte(p, ' '); break;
                case 'r':  str_push_byte(p, ' '); break;
                case 't':  str_push_byte(p, ' '); break;
                default:   str_push_byte(p, c); break;
                }
                continue;
            }
            if (c == '\\') {
                p->str_escape = true;
                continue;
            }
            if (c == '"') {
                on_string_end(p);
                continue;
            }
            p->str_hi_surrogate = 0;
            str_push_byte(p, c);
            continue;
        }

        if (p->state == ST_PRIM) {
            const unsigned char uc = (unsigned char)c;
            if (isalnum(uc) || c == '-' || c == '+' || c == '.') {
                if (p->prim_len + 1 < sizeof(p->prim_buf)) {
                    p->prim_buf[p->prim_len++] = c;
                }
                continue;
            }
            on_prim_end(p);
            // Fall through to re-handle delimiter c in ST_AFTER_VAL
        }

        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;

        switch (p->state) {
        case ST_OBJ_KEY_OR_END:
            if (c == '"') {
                start_string(p, true);
            } else if (c == '}') {
                if (!pop_container(p, FRAME_OBJ)) return;
                p->cur_key = KEY_NONE;
                p->state = ST_AFTER_VAL;
            } else {
                p->error = true;
            }
            break;

        case ST_OBJ_COLON:
            if (c == ':') {
                p->state = ST_VAL;
            } else {
                p->error = true;
            }
            break;

        case ST_AFTER_VAL:
            if (c == ',') {
                p->cur_key = KEY_NONE;
                if (p->overflow_depth > 0) {
                    // When inside an overflowed container we don't know if it's OBJ or ARR,
                    // wait for next token via ST_VAL? Wait: if it's OBJ, next token is key '"'.
                    // Better: keep SP_MAX_DEPTH large enough (24); Spotify JSON max depth is ~6.
                    p->state = ST_VAL;
                } else {
                    p->state = (current_type(p) == FRAME_OBJ) ? ST_OBJ_KEY_OR_END : ST_VAL;
                }
            } else if (c == '}') {
                if (!pop_container(p, FRAME_OBJ)) return;
                p->cur_key = KEY_NONE;
                p->state = ST_AFTER_VAL;
            } else if (c == ']') {
                if (!pop_container(p, FRAME_ARR)) return;
                p->cur_key = KEY_NONE;
                p->state = ST_AFTER_VAL;
            } else {
                p->error = true;
            }
            break;

        case ST_VAL:
        default:
            if (c == '{') {
                uint8_t next_path = PATH_IGNORE;
                if (p->depth == 0) {
                    next_path = PATH_ROOT;
                } else if (p->overflow_depth == 0) {
                    const uint8_t cur_path = current_path(p);
                    if (current_type(p) == FRAME_OBJ) {
                        if (cur_path == PATH_ROOT && p->cur_key == KEY_ITEM) next_path = PATH_ITEM;
                        else if (cur_path == PATH_ITEM && p->cur_key == KEY_SHOW) next_path = PATH_ITEM_SHOW;
                    } else if (cur_path == PATH_ITEM_ARTISTS) {
                        next_path = PATH_ITEM_ARTIST_OBJ;
                    }
                }
                push_container(p, FRAME_OBJ, next_path);
                p->cur_key = KEY_NONE;
                p->state = ST_OBJ_KEY_OR_END;
            } else if (c == '[') {
                uint8_t next_path = PATH_IGNORE;
                if (p->overflow_depth == 0 && current_type(p) == FRAME_OBJ &&
                    current_path(p) == PATH_ITEM && p->cur_key == KEY_ARTISTS) {
                    next_path = PATH_ITEM_ARTISTS;
                }
                push_container(p, FRAME_ARR, next_path);
                p->cur_key = KEY_NONE;
                p->state = ST_VAL;
            } else if (c == ']') {
                if (!pop_container(p, FRAME_ARR)) return;
                p->cur_key = KEY_NONE;
                p->state = ST_AFTER_VAL;
            } else if (c == '"') {
                start_string(p, false);
            } else {
                p->prim_len = 0;
                p->prim_buf[p->prim_len++] = c;
                p->state = ST_PRIM;
            }
            break;
        }
    }
}

bool spotify_track_parse_finish(const spotify_track_parser_t *p, spotify_playback_t *out)
{
    if (!p || !out || p->error || p->depth != 0 || p->overflow_depth != 0) return false;
    *out = p->pb;
    if (out->artist[0] == '\0' && p->show_name[0] != '\0') {
        copy_trunc(out->artist, sizeof(out->artist), p->show_name);
    }
    if (out->title[0] != '\0' || out->id[0] != '\0' || out->is_ad) {
        out->valid = true;
    }
    return out->valid;
}

// ---------- token response parser ----------

static size_t parse_json_str(const char *src, size_t len, size_t i, char *dst, size_t dst_size)
{
    // i points just after opening '"'
    size_t out_len = 0;
    while (i < len) {
        char c = src[i++];
        if (c == '\\' && i < len) {
            c = src[i++];
            switch (c) {
            case '"':  c = '"'; break;
            case '\\': c = '\\'; break;
            case '/':  c = '/'; break;
            default:   break;
            }
        } else if (c == '"') {
            break;
        }
        if (dst && out_len + 1 < dst_size) dst[out_len++] = c;
    }
    if (dst && dst_size > 0) dst[out_len] = '\0';
    return i;
}

bool spotify_token_parse(const char *json, size_t len, spotify_token_resp_t *out)
{
    if (!json || !out) return false;
    memset(out, 0, sizeof(*out));
    out->expires_in = 3600;

    size_t i = 0;
    int depth = 0;
    while (i < len) {
        const char c = json[i++];
        if (c == '{') {
            depth++;
        } else if (c == '}') {
            if (depth > 0) depth--;
        } else if (c == '"') {
            char key[32];
            i = parse_json_str(json, len, i, key, sizeof(key));
            while (i < len && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) i++;
            if (i < len && json[i] == ':' && depth == 1) {
                i++;
                while (i < len && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) i++;
                if (i < len && json[i] == '"') {
                    i++;
                    if (strcmp(key, "access_token") == 0) {
                        i = parse_json_str(json, len, i, out->access_token, sizeof(out->access_token));
                    } else if (strcmp(key, "refresh_token") == 0) {
                        i = parse_json_str(json, len, i, out->refresh_token, sizeof(out->refresh_token));
                    } else {
                        i = parse_json_str(json, len, i, NULL, 0);
                    }
                } else if (strcmp(key, "expires_in") == 0 && i < len && isdigit((unsigned char)json[i])) {
                    uint32_t v = 0;
                    while (i < len && isdigit((unsigned char)json[i])) {
                        v = v * 10u + (uint32_t)(json[i] - '0');
                        i++;
                    }
                    if (v > 0) out->expires_in = v;
                }
            }
        }
    }
    return out->access_token[0] != '\0';
}
