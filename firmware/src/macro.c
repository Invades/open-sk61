#include "wt59f164.h"
#include "macro.h"
#include "keymap.h"

/* VIA Protocol v12 Macro Engine (16 macros, 512-byte NUL-delimited buffer).
 * Supports QMK/VIA send_string format:
 *   - Plain ASCII text (0x20..0x7E, '\n', '\t')
 *   - 0x01 0x01 <kc>         : SS_TAP_CODE (tap 8-bit HID keycode)
 *   - 0x01 0x02 <kc>         : SS_DOWN_CODE (press & hold keycode/modifier)
 *   - 0x01 0x03 <kc>         : SS_UP_CODE (release keycode/modifier)
 *   - 0x01 0x04 <digits...>| : SS_DELAY_CODE (non-blocking delay in ms)
 */

#define SS_QMK_PREFIX 0x01U
#define SS_TAP_CODE   0x01U
#define SS_DOWN_CODE  0x02U
#define SS_UP_CODE    0x03U
#define SS_DELAY_CODE 0x04U

#define MACRO_TAP_MS  10U

static uint8_t g_macro_buf[MACRO_BUFFER_SIZE];

/* Non-blocking playback state */
static bool     g_playing = false;
static uint16_t g_pos = 0;
static uint32_t g_wait_until_ms = 0;
static uint8_t  g_pending_release_kc = 0;
static uint8_t  g_pending_release_mod = 0;

/* Currently held macro HID state */
static uint8_t  g_held_mods = 0;
static uint8_t  g_held_keys[6];

/* Compact US-QWERTY ASCII 0x20..0x7E -> HID keycode (bit 7 = Left Shift needed) */
#define SH 0x80U
static const uint8_t g_ascii_to_hid[95] = {
    /* 0x20 ' ' */ 0x2C,
    /* 0x21 '!' */ 0x1E | SH,
    /* 0x22 '"' */ 0x34 | SH,
    /* 0x23 '#' */ 0x20 | SH,
    /* 0x24 '$' */ 0x21 | SH,
    /* 0x25 '%' */ 0x22 | SH,
    /* 0x26 '&' */ 0x24 | SH,
    /* 0x27 ''' */ 0x34,
    /* 0x28 '(' */ 0x26 | SH,
    /* 0x29 ')' */ 0x27 | SH,
    /* 0x2A '*' */ 0x25 | SH,
    /* 0x2B '+' */ 0x2E | SH,
    /* 0x2C ',' */ 0x36,
    /* 0x2D '-' */ 0x2D,
    /* 0x2E '.' */ 0x37,
    /* 0x2F '/' */ 0x38,
    /* 0x30 '0'..'9' */
    0x27, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26,
    /* 0x3A ':' */ 0x33 | SH,
    /* 0x3B ';' */ 0x33,
    /* 0x3C '<' */ 0x36 | SH,
    /* 0x3D '=' */ 0x2E,
    /* 0x3E '>' */ 0x37 | SH,
    /* 0x3F '?' */ 0x38 | SH,
    /* 0x40 '@' */ 0x1F | SH,
    /* 0x41 'A'..'Z' */
    0x04|SH, 0x05|SH, 0x06|SH, 0x07|SH, 0x08|SH, 0x09|SH, 0x0A|SH, 0x0B|SH,
    0x0C|SH, 0x0D|SH, 0x0E|SH, 0x0F|SH, 0x10|SH, 0x11|SH, 0x12|SH, 0x13|SH,
    0x14|SH, 0x15|SH, 0x16|SH, 0x17|SH, 0x18|SH, 0x19|SH, 0x1A|SH, 0x1B|SH,
    0x1C|SH, 0x1D|SH,
    /* 0x5B '[' */ 0x2F,
    /* 0x5C '\' */ 0x31,
    /* 0x5D ']' */ 0x30,
    /* 0x5E '^' */ 0x23 | SH,
    /* 0x5F '_' */ 0x2D | SH,
    /* 0x60 '`' */ 0x35,
    /* 0x61 'a'..'z' */
    0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,
    0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13,
    0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B,
    0x1C, 0x1D,
    /* 0x7B '{' */ 0x2F | SH,
    /* 0x7C '|' */ 0x31 | SH,
    /* 0x7D '}' */ 0x30 | SH,
    /* 0x7E '~' */ 0x35 | SH,
};

static void held_add_kc(uint8_t kc) {
    if (kc >= 0xE0U && kc <= 0xE7U) {
        g_held_mods |= (uint8_t)(1U << (kc - 0xE0U));
        return;
    }
    if (kc < 0x04U) return;
    for (uint8_t i = 0; i < 6; i++) {
        if (g_held_keys[i] == kc) return;
    }
    for (uint8_t i = 0; i < 6; i++) {
        if (g_held_keys[i] == 0) {
            g_held_keys[i] = kc;
            return;
        }
    }
}

static void held_del_kc(uint8_t kc) {
    if (kc >= 0xE0U && kc <= 0xE7U) {
        g_held_mods &= (uint8_t)~(1U << (kc - 0xE0U));
        return;
    }
    for (uint8_t i = 0; i < 6; i++) {
        if (g_held_keys[i] == kc) g_held_keys[i] = 0;
    }
}

static void held_clear_all(void) {
    g_held_mods = 0;
    for (uint8_t i = 0; i < 6; i++) g_held_keys[i] = 0;
    g_pending_release_kc = 0;
    g_pending_release_mod = 0;
}

void macro_reset(void) {
    for (uint16_t i = 0; i < MACRO_BUFFER_SIZE; i++) g_macro_buf[i] = 0;
    g_playing = false;
    held_clear_all();
}

void macro_init(void) {
    macro_reset();
}

void macro_trigger(uint8_t id) {
    if (id >= MACRO_COUNT) return;
    /* Locate NUL-terminated macro #id in g_macro_buf */
    uint16_t p = 0;
    uint8_t cur = 0;
    while (cur < id && p < MACRO_BUFFER_SIZE) {
        if (g_macro_buf[p] == 0) cur++;
        p++;
    }
    if (p >= MACRO_BUFFER_SIZE || g_macro_buf[p] == 0) return;

    held_clear_all();
    g_pos = p;
    g_playing = true;
    g_wait_until_ms = timer_read_ms();
}

bool macro_task(uint32_t now_ms) {
    if (!g_playing) return false;
    if ((int32_t)(now_ms - g_wait_until_ms) < 0) return false;

    /* Finish release phase of a tapped key/char first */
    if (g_pending_release_kc != 0 || g_pending_release_mod != 0) {
        if (g_pending_release_kc) held_del_kc(g_pending_release_kc);
        if (g_pending_release_mod) g_held_mods &= (uint8_t)~g_pending_release_mod;
        g_pending_release_kc = 0;
        g_pending_release_mod = 0;
        g_wait_until_ms = now_ms + MACRO_TAP_MS;
        return true;
    }

    if (g_pos >= MACRO_BUFFER_SIZE || g_macro_buf[g_pos] == 0) {
        g_playing = false;
        held_clear_all();
        return true;
    }

    uint8_t b = g_macro_buf[g_pos++];
    if (b == SS_QMK_PREFIX && g_pos < MACRO_BUFFER_SIZE) {
        uint8_t op = g_macro_buf[g_pos++];
        if (op == SS_TAP_CODE && g_pos < MACRO_BUFFER_SIZE) {
            uint8_t kc = g_macro_buf[g_pos++];
            held_add_kc(kc);
            g_pending_release_kc = kc;
            g_wait_until_ms = now_ms + MACRO_TAP_MS;
            return true;
        } else if (op == SS_DOWN_CODE && g_pos < MACRO_BUFFER_SIZE) {
            uint8_t kc = g_macro_buf[g_pos++];
            held_add_kc(kc);
            g_wait_until_ms = now_ms + MACRO_TAP_MS;
            return true;
        } else if (op == SS_UP_CODE && g_pos < MACRO_BUFFER_SIZE) {
            uint8_t kc = g_macro_buf[g_pos++];
            held_del_kc(kc);
            g_wait_until_ms = now_ms + MACRO_TAP_MS;
            return true;
        } else if (op == SS_DELAY_CODE) {
            uint32_t ms = 0;
            while (g_pos < MACRO_BUFFER_SIZE) {
                uint8_t d = g_macro_buf[g_pos++];
                if (d == '|' || d == 0) {
                    if (d == 0) g_pos--;
                    break;
                }
                if (d >= '0' && d <= '9') {
                    ms = ms * 10UL + (uint32_t)(d - '0');
                }
            }
            if (ms > 10000UL) ms = 10000UL;
            g_wait_until_ms = now_ms + ms;
            return false;
        }
        return false;
    }

    /* Plain ASCII character */
    uint8_t kc = 0;
    uint8_t mod = 0;
    if (b == '\n' || b == '\r') {
        kc = 0x28U; /* Enter */
    } else if (b == '\t') {
        kc = 0x2BU; /* Tab */
    } else if (b >= 0x20U && b <= 0x7EU) {
        uint8_t enc = g_ascii_to_hid[b - 0x20U];
        kc = enc & 0x7FU;
        if (enc & SH) mod = 0x02U; /* Left Shift */
    }

    if (kc != 0) {
        if (mod) g_held_mods |= mod;
        held_add_kc(kc);
        g_pending_release_kc = kc;
        g_pending_release_mod = mod;
        g_wait_until_ms = now_ms + MACRO_TAP_MS;
        return true;
    }

    return false;
}

void macro_apply_to_report(uint8_t *mods, uint8_t keys[6], uint8_t *kcnt) {
    *mods |= g_held_mods;
    for (uint8_t i = 0; i < 6; i++) {
        uint8_t kc = g_held_keys[i];
        if (kc == 0) continue;
        bool dup = false;
        for (uint8_t j = 0; j < *kcnt; j++) {
            if (keys[j] == kc) { dup = true; break; }
        }
        if (!dup && *kcnt < 6) {
            keys[(*kcnt)++] = kc;
        }
    }
}

void macro_get_buffer(uint16_t offset, uint8_t *dst, uint8_t size) {
    for (uint8_t i = 0; i < size; i++) {
        uint16_t idx = (uint16_t)(offset + i);
        dst[i] = (idx < MACRO_BUFFER_SIZE) ? g_macro_buf[idx] : 0;
    }
}

void macro_set_buffer(uint16_t offset, const uint8_t *src, uint8_t size) {
    for (uint8_t i = 0; i < size; i++) {
        uint16_t idx = (uint16_t)(offset + i);
        if (idx < MACRO_BUFFER_SIZE) g_macro_buf[idx] = src[i];
    }
}

uint8_t *macro_raw_buffer(void) {
    return g_macro_buf;
}
