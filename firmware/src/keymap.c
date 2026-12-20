#include "wt59f164.h"
#include "keymap.h"
#include "matrix.h"
#include "usb.h"
#include "macro.h"
#include "rgb.h"

/* Default 61-key SK61 RGB layout across 4 layers (5 rows x 14 cols matching matrix.c).
 * Note: Fn at (4,12) is an ordinary remappable MO(1) key - NOT hardcoded!
 * Fn + Esc (Layer 1, (0,0)) = KC_GRV; hold Esc on plug-in for CDBoot recovery. */
static const uint16_t g_default_keymap[KEYMAP_LAYERS][MATRIX_ROWS][MATRIX_COLS] = {
    /* Layer 0: Base QWERTY */
    [0] = {
        { KC_ESC,  KC_1,    KC_2,    KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    KC_MINS, KC_EQL,  KC_BSPC },
        { KC_TAB,  KC_Q,    KC_W,    KC_E,    KC_R,    KC_T,    KC_Y,    KC_U,    KC_I,    KC_O,    KC_P,    KC_LBRC, KC_RBRC, KC_BSLS },
        { KC_CAPS, KC_A,    KC_S,    KC_D,    KC_F,    KC_G,    KC_H,    KC_J,    KC_K,    KC_L,    KC_SCLN, KC_QUOT, KC_ENT,  KC_NO   },
        { KC_LSFT, KC_Z,    KC_X,    KC_C,    KC_V,    KC_B,    KC_N,    KC_M,    KC_COMM, KC_DOT,  KC_SLSH, KC_NO,   KC_RSFT, KC_NO   },
        { KC_LCTL, KC_LGUI, KC_LALT, KC_NO,   KC_NO,   KC_SPC,  KC_NO,   KC_NO,   KC_NO,   KC_RALT, KC_APP,  KC_RCTL, MO(1),   KC_NO   },
    },
    /* Layer 1: Fn layer (F1-F12, Arrows on / RAlt App RCtrl, Nav, Media) */
    [1] = {
        { KC_GRV,  KC_F1,   KC_F2,   KC_F3,   KC_F4,   KC_F5,   KC_F6,   KC_F7,   KC_F8,   KC_F9,   KC_F10,  KC_F11,  KC_F12,  KC_TRNS },
        { KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_PSCR, KC_SCRL, KC_PAUS, KC_TRNS, KC_TRNS, KC_TRNS, KC_DEL  },
        { KC_TRNS, KC_MPLY, KC_MPRV, KC_MNXT, KC_MUTE, KC_VOLD, KC_VOLU, KC_INS,  KC_HOME, KC_PGUP, KC_TRNS, KC_TRNS, KC_TRNS, KC_NO   },
        { KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_DEL,  KC_END,  KC_PGDN, KC_UP,   KC_NO,   KC_TRNS, KC_NO   },
        { KC_TRNS, KC_TRNS, KC_TRNS, KC_NO,   KC_NO,   KC_TRNS, KC_NO,   KC_NO,   KC_NO,   KC_LEFT, KC_DOWN, KC_RGHT, KC_TRNS, KC_NO   },
    },
    /* Layer 2: User Layer 2 (transparent by default, editable live in VIA) */
    [2] = {
        { KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS },
        { KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS },
        { KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_NO   },
        { KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_NO,   KC_TRNS, KC_NO   },
        { KC_TRNS, KC_TRNS, KC_TRNS, KC_NO,   KC_NO,   KC_TRNS, KC_NO,   KC_NO,   KC_NO,   KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_NO   },
    },
    /* Layer 3: User Layer 3 (transparent by default, editable live in VIA) */
    [3] = {
        { KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS },
        { KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS },
        { KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_NO   },
        { KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_NO,   KC_TRNS, KC_NO   },
        { KC_TRNS, KC_TRNS, KC_TRNS, KC_NO,   KC_NO,   KC_TRNS, KC_NO,   KC_NO,   KC_NO,   KC_TRNS, KC_TRNS, KC_TRNS, KC_TRNS, KC_NO   },
    }
};

static uint16_t g_keymap[KEYMAP_LAYERS][MATRIX_ROWS][MATRIX_COLS];
static uint16_t g_tapping_term_ms = 200;

/* Per-key state to bind releases to press-time resolved actions & track Tap-Hold */
enum {
    KS_UP = 0,
    KS_DOWN_RESOLVED = 1,
    KS_TAPHOLD_PENDING = 2,
    KS_TAPHOLD_HELD = 3,
};

typedef struct {
    uint8_t  state;
    uint16_t kc;          /* Press-time keycode (or tap-hold original keycode) */
    uint32_t press_ms;
} key_state_t;

static key_state_t g_ks[MATRIX_ROWS][MATRIX_COLS];
static uint16_t g_prev_matrix[MATRIX_ROWS];
static uint8_t  g_toggled_layers = 0;   /* Bitmask of TG() layers */
static uint8_t  g_momentary_layers = 0; /* Bitmask of active MO() / held LT() layers */

/* Active HID state */
static uint8_t  g_kbd_report[8];
static uint8_t  g_last_kbd_report[8];
static uint16_t g_consumer_usage = 0;
static uint16_t g_last_consumer_usage = 0;

/* Pending synthetic tap pulse (for tap-hold released before tapping term) */
static uint8_t  g_tap_kc = 0;
static uint32_t g_tap_until_ms = 0;

static uint16_t resolve_keycode(uint8_t row, uint8_t col) {
    uint8_t active = (uint8_t)(g_toggled_layers | g_momentary_layers);
    for (int l = KEYMAP_LAYERS - 1; l >= 0; l--) {
        if (l == 0 || (active & (1U << l))) {
            uint16_t kc = g_keymap[l][row][col];
            if (kc != KC_TRNS) return kc;
        }
    }
    return KC_NO;
}

static uint16_t consumer_usage_for_kc(uint16_t kc) {
    switch (kc) {
        case KC_MUTE: return 0x00E2; /* Audio Mute */
        case KC_VOLU: return 0x00E9; /* Audio Vol Up */
        case KC_VOLD: return 0x00EA; /* Audio Vol Down */
        case KC_MNXT: return 0x00B5; /* Scan Next Track */
        case KC_MPRV: return 0x00B6; /* Scan Previous Track */
        case KC_MSTP: return 0x00B7; /* Stop */
        case KC_MPLY: return 0x00CD; /* Play/Pause */
        case KC_MSEL: return 0x0183; /* AL Consumer Control Config (Media Player) */
        case KC_EJCT: return 0x00B8; /* Eject */
        case KC_MAIL: return 0x018A; /* AL Email Reader */
        case KC_CALC: return 0x0192; /* AL Calculator */
        case KC_MYCM: return 0x0194; /* AL Local Machine Browser */
        case KC_WSCH: return 0x0221; /* AC Search */
        case KC_WHOM: return 0x0223; /* AC Home */
        case KC_WBAK: return 0x0224; /* AC Back */
        case KC_WFWD: return 0x0225; /* AC Forward */
        case KC_WSTP: return 0x0226; /* AC Stop */
        case KC_WREF: return 0x0227; /* AC Refresh */
        case KC_WFAV: return 0x022A; /* AC Bookmarks */
        case KC_MFFD: return 0x00B3; /* Fast Forward */
        case KC_MRWD: return 0x00B4; /* Rewind */
        case KC_BRIU: return 0x006F; /* Display Brightness Increment */
        case KC_BRID: return 0x0070; /* Display Brightness Decrement */
        default:      return 0;
    }
}

static bool is_taphold(uint16_t kc) {
    return (kc >= QK_MOD_TAP && kc <= QK_MOD_TAP_MAX) ||
           (kc >= QK_LAYER_TAP && kc <= QK_LAYER_TAP_MAX);
}

static uint8_t mod_bits_from_qmk5(uint8_t mod5) {
    /* QMK 5-bit mod encoding: bit4=right-hand, bits3..0=GUI,ALT,SFT,CTL */
    uint8_t low4 = mod5 & 0x0FU;
    return (mod5 & 0x10U) ? (uint8_t)(low4 << 4) : low4;
}

static void activate_taphold_as_hold(key_state_t *ks) {
    ks->state = KS_TAPHOLD_HELD;
    if (ks->kc >= QK_LAYER_TAP && ks->kc <= QK_LAYER_TAP_MAX) {
        uint8_t layer = (uint8_t)((ks->kc >> 8) & 0x0FU);
        if (layer < KEYMAP_LAYERS) g_momentary_layers |= (uint8_t)(1U << layer);
    }
}

static void promote_all_pending_tapholds(void) {
    /* Permissive hold / hold-on-other-key: if another key is pressed while a
     * tap-hold key is pending, immediately commit the tap-hold as HOLD first! */
    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            if (g_ks[r][c].state == KS_TAPHOLD_PENDING) {
                activate_taphold_as_hold(&g_ks[r][c]);
            }
        }
    }
}

static void rebuild_reports(uint32_t now_ms) {
    uint8_t mods = 0;
    uint8_t keys[6] = { 0 };
    uint8_t kcnt = 0;
    uint16_t cons = 0;
    uint8_t mom_layers = 0;

    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            key_state_t *ks = &g_ks[r][c];
            if (ks->state == KS_UP || ks->state == KS_TAPHOLD_PENDING) continue;

            uint16_t kc = ks->kc;
            if (ks->state == KS_TAPHOLD_HELD) {
                if (kc >= QK_MOD_TAP && kc <= QK_MOD_TAP_MAX) {
                    mods |= mod_bits_from_qmk5((uint8_t)((kc >> 8) & 0x1FU));
                } else if (kc >= QK_LAYER_TAP && kc <= QK_LAYER_TAP_MAX) {
                    uint8_t layer = (uint8_t)((kc >> 8) & 0x0FU);
                    if (layer < KEYMAP_LAYERS) mom_layers |= (uint8_t)(1U << layer);
                }
                continue;
            }

            if (kc >= QK_MOMENTARY && kc < (QK_MOMENTARY + KEYMAP_LAYERS)) {
                mom_layers |= (uint8_t)(1U << (kc - QK_MOMENTARY));
            } else if (kc >= QK_MODS_MIN && kc <= QK_MODS_MAX) {
                mods |= mod_bits_from_qmk5((uint8_t)((kc >> 8) & 0x1FU));
                uint8_t base = (uint8_t)(kc & 0xFFU);
                if (base >= 0x04 && base <= 0xE7 && kcnt < 6) keys[kcnt++] = base;
            } else if (kc >= KC_LCTL && kc <= KC_RGUI) {
                mods |= (uint8_t)(1U << (kc - KC_LCTL));
            } else if (kc >= KC_MUTE && kc <= KC_BRID) {
                cons = consumer_usage_for_kc(kc);
            } else if (kc >= 0x0004 && kc <= 0x00E7) {
                if (kcnt < 6) keys[kcnt++] = (uint8_t)kc;
            }
        }
    }

    if (g_tap_kc != 0) {
        if ((int32_t)(g_tap_until_ms - now_ms) > 0) {
            if (kcnt < 6) keys[kcnt++] = g_tap_kc;
        } else {
            g_tap_kc = 0;
        }
    }

    macro_apply_to_report(&mods, keys, &kcnt);

    g_momentary_layers = mom_layers;
    g_kbd_report[0] = mods;
    g_kbd_report[1] = 0;
    for (uint8_t i = 0; i < 6; i++) g_kbd_report[2 + i] = keys[i];
    g_consumer_usage = cons;
}

void keymap_reset_defaults(void) {
    for (uint8_t l = 0; l < KEYMAP_LAYERS; l++) {
        for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
            for (uint8_t c = 0; c < MATRIX_COLS; c++) {
                g_keymap[l][r][c] = g_default_keymap[l][r][c];
            }
        }
    }
    g_tapping_term_ms = 200;
}

void keymap_init(void) {
    keymap_reset_defaults();
    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        g_prev_matrix[r] = 0;
        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            g_ks[r][c].state = KS_UP;
            g_ks[r][c].kc = KC_NO;
            g_ks[r][c].press_ms = 0;
        }
    }
    for (uint8_t i = 0; i < 8; i++) {
        g_kbd_report[i] = 0;
        g_last_kbd_report[i] = 0;
    }
}

void keymap_task(bool matrix_changed) {
    uint32_t now = timer_read_ms();
    bool dirty = false;

    /* 1. Check elapsed tapping term on any pending tap-hold keys */
    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            key_state_t *ks = &g_ks[r][c];
            if (ks->state == KS_TAPHOLD_PENDING &&
                (uint32_t)(now - ks->press_ms) >= g_tapping_term_ms) {
                activate_taphold_as_hold(ks);
                dirty = true;
            }
        }
    }

    /* 2. Process matrix edges */
    if (matrix_changed) {
        for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
            uint16_t cur = matrix_get_row(r);
            uint16_t diff = cur ^ g_prev_matrix[r];
            if (!diff) continue;
            g_prev_matrix[r] = cur;

            for (uint8_t c = 0; c < MATRIX_COLS; c++) {
                uint16_t bit = (uint16_t)(1U << c);
                if (!(diff & bit)) continue;

                key_state_t *ks = &g_ks[r][c];
                if (cur & bit) {
                    /* Key pressed: first promote any pending tap-holds (permissive hold) */
                    promote_all_pending_tapholds();
                    rgb_notify_keypress(r, c);
                    uint16_t kc = resolve_keycode(r, c);
                    if (kc == QK_BOOT) {
                        reboot_to_cdboot();
                    } else if (kc >= QK_MACRO_0 && kc <= QK_MACRO_MAX) {
                        macro_trigger((uint8_t)(kc - QK_MACRO_0));
                        ks->state = KS_DOWN_RESOLVED;
                        ks->kc = KC_NO;
                    } else if (kc >= QK_TOGGLE_LAYER && kc < (QK_TOGGLE_LAYER + KEYMAP_LAYERS)) {
                        g_toggled_layers ^= (uint8_t)(1U << (kc - QK_TOGGLE_LAYER));
                        ks->state = KS_DOWN_RESOLVED;
                        ks->kc = KC_NO;
                    } else if (is_taphold(kc)) {
                        ks->state = KS_TAPHOLD_PENDING;
                        ks->kc = kc;
                        ks->press_ms = now;
                    } else {
                        ks->state = KS_DOWN_RESOLVED;
                        ks->kc = kc;
                    }
                    dirty = true;
                } else {
                    /* Key released */
                    if (ks->state == KS_TAPHOLD_PENDING) {
                        /* Released before tapping term -> emit tap keycode for 20ms */
                        g_tap_kc = (uint8_t)(ks->kc & 0xFFU);
                        g_tap_until_ms = now + 20U;
                    }
                    ks->state = KS_UP;
                    ks->kc = KC_NO;
                    dirty = true;
                }
            }
        }
    }

    if (g_tap_kc != 0 && (int32_t)(g_tap_until_ms - now) <= 0) {
        dirty = true;
    }

    if (macro_task(now)) {
        dirty = true;
    }

    if (dirty) {
        rebuild_reports(now);
    }

    /* 3. Push USB HID reports whenever state differs */
    if (usb_is_configured()) {
        bool kbd_diff = false;
        for (uint8_t i = 0; i < 8; i++) {
            if (g_kbd_report[i] != g_last_kbd_report[i]) { kbd_diff = true; break; }
        }
        if (kbd_diff && usb_send_keyboard(g_kbd_report)) {
            for (uint8_t i = 0; i < 8; i++) g_last_kbd_report[i] = g_kbd_report[i];
        }
        if (g_consumer_usage != g_last_consumer_usage &&
            usb_send_consumer(g_consumer_usage)) {
            g_last_consumer_usage = g_consumer_usage;
        }
    }
}

uint16_t keymap_get_keycode(uint8_t layer, uint8_t row, uint8_t col) {
    if (layer >= KEYMAP_LAYERS || row >= MATRIX_ROWS || col >= MATRIX_COLS) return KC_NO;
    return g_keymap[layer][row][col];
}

void keymap_set_keycode(uint8_t layer, uint8_t row, uint8_t col, uint16_t kc) {
    if (layer >= KEYMAP_LAYERS || row >= MATRIX_ROWS || col >= MATRIX_COLS) return;
    g_keymap[layer][row][col] = kc;
}

void keymap_set_tapping_term(uint16_t ms) {
    if (ms < 50) ms = 50;
    if (ms > 1000) ms = 1000;
    g_tapping_term_ms = ms;
}

uint16_t keymap_get_tapping_term(void) {
    return g_tapping_term_ms;
}

uint16_t *keymap_raw_buffer(void) {
    return &g_keymap[0][0][0];
}
