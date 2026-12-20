#ifndef KEYMAP_H
#define KEYMAP_H

#include <stdint.h>
#include <stdbool.h>
#include "matrix.h"

#define KEYMAP_LAYERS 4

/* QMK-compatible 16-bit Keycodes (matching VIA / QMK quantum_keycodes.h) */
#define KC_NO       0x0000
#define KC_TRNS     0x0001
#define KC_A        0x0004
#define KC_B        0x0005
#define KC_C        0x0006
#define KC_D        0x0007
#define KC_E        0x0008
#define KC_F        0x0009
#define KC_G        0x000A
#define KC_H        0x000B
#define KC_I        0x000C
#define KC_J        0x000D
#define KC_K        0x000E
#define KC_L        0x000F
#define KC_M        0x0010
#define KC_N        0x0011
#define KC_O        0x0012
#define KC_P        0x0013
#define KC_Q        0x0014
#define KC_R        0x0015
#define KC_S        0x0016
#define KC_T        0x0017
#define KC_U        0x0018
#define KC_V        0x0019
#define KC_W        0x001A
#define KC_X        0x001B
#define KC_Y        0x001C
#define KC_Z        0x001D
#define KC_1        0x001E
#define KC_2        0x001F
#define KC_3        0x0020
#define KC_4        0x0021
#define KC_5        0x0022
#define KC_6        0x0023
#define KC_7        0x0024
#define KC_8        0x0025
#define KC_9        0x0026
#define KC_0        0x0027
#define KC_ENT      0x0028
#define KC_ESC      0x0029
#define KC_BSPC     0x002A
#define KC_TAB      0x002B
#define KC_SPC      0x002C
#define KC_MINS     0x002D
#define KC_EQL      0x002E
#define KC_LBRC     0x002F
#define KC_RBRC     0x0030
#define KC_BSLS     0x0031
#define KC_SCLN     0x0033
#define KC_QUOT     0x0034
#define KC_GRV      0x0035
#define KC_COMM     0x0036
#define KC_DOT      0x0037
#define KC_SLSH     0x0038
#define KC_CAPS     0x0039
#define KC_F1       0x003A
#define KC_F2       0x003B
#define KC_F3       0x003C
#define KC_F4       0x003D
#define KC_F5       0x003E
#define KC_F6       0x003F
#define KC_F7       0x0040
#define KC_F8       0x0041
#define KC_F9       0x0042
#define KC_F10      0x0043
#define KC_F11      0x0044
#define KC_F12      0x0045
#define KC_PSCR     0x0046
#define KC_SCRL     0x0047
#define KC_PAUS     0x0048
#define KC_INS      0x0049
#define KC_HOME     0x004A
#define KC_PGUP     0x004B
#define KC_DEL      0x004C
#define KC_END      0x004D
#define KC_PGDN     0x004E
#define KC_RGHT     0x004F
#define KC_LEFT     0x0050
#define KC_DOWN     0x0051
#define KC_UP       0x0052
#define KC_APP      0x0065

/* Consumer / Media keycodes (QMK 0x00A8..0x00BE) */
#define KC_MUTE     0x00A8
#define KC_VOLU     0x00A9
#define KC_VOLD     0x00AA
#define KC_MNXT     0x00AB
#define KC_MPRV     0x00AC
#define KC_MSTP     0x00AD
#define KC_MPLY     0x00AE
#define KC_MSEL     0x00AF
#define KC_EJCT     0x00B0
#define KC_MAIL     0x00B1
#define KC_CALC     0x00B2
#define KC_MYCM     0x00B3
#define KC_WSCH     0x00B4
#define KC_WHOM     0x00B5
#define KC_WBAK     0x00B6
#define KC_WFWD     0x00B7
#define KC_WSTP     0x00B8
#define KC_WREF     0x00B9
#define KC_WFAV     0x00BA
#define KC_MFFD     0x00BB
#define KC_MRWD     0x00BC
#define KC_BRIU     0x00BD
#define KC_BRID     0x00BE

/* Modifiers */
#define KC_LCTL     0x00E0
#define KC_LSFT     0x00E1
#define KC_LALT     0x00E2
#define KC_LGUI     0x00E3
#define KC_RCTL     0x00E4
#define KC_RSFT     0x00E5
#define KC_RALT     0x00E6
#define KC_RGUI     0x00E7

/* QMK Quantum Layer, Tap-Hold, Mod-Combo & Macro keycode ranges (QMK v0.22+ / VIA v12) */
#define QK_MODS_MIN     0x0100
#define QK_MODS_MAX     0x1FFF
#define QK_MOD_TAP      0x2000
#define QK_MOD_TAP_MAX  0x3FFF
#define QK_LAYER_TAP    0x4000
#define QK_LAYER_TAP_MAX 0x4FFF
#define QK_MOMENTARY    0x5220
#define QK_TOGGLE_LAYER 0x5260
#define QK_MACRO_0      0x7700
#define QK_MACRO_MAX    0x770F
#define QK_BOOT         0x7C00

#define MO(layer)       (QK_MOMENTARY | ((layer) & 0x1F))
#define TG(layer)       (QK_TOGGLE_LAYER | ((layer) & 0x1F))
#define LT(layer, kc)   (QK_LAYER_TAP | (((layer) & 0x0F) << 8) | ((kc) & 0xFF))
#define MT(mod, kc)     (QK_MOD_TAP | (((mod) & 0x1F) << 8) | ((kc) & 0xFF))

void keymap_init(void);
void keymap_reset_defaults(void);
void keymap_task(bool matrix_changed);

uint16_t keymap_get_keycode(uint8_t layer, uint8_t row, uint8_t col);
void keymap_set_keycode(uint8_t layer, uint8_t row, uint8_t col, uint16_t kc);
void keymap_set_tapping_term(uint16_t ms);
uint16_t keymap_get_tapping_term(void);
uint16_t *keymap_raw_buffer(void);

#endif /* KEYMAP_H */
