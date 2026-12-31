#include "wt59f164.h"
#include "usb.h"
#include "keymap.h"
#include "matrix.h"
#include "macro.h"
#include "rgb.h"
#include "storage.h"

/* Standard VIA Protocol v12 command IDs (compatible with usevia.app) */
enum {
    VIA_ID_GET_PROTOCOL_VERSION       = 0x01,
    VIA_ID_GET_KEYBOARD_VALUE         = 0x02,
    VIA_ID_SET_KEYBOARD_VALUE         = 0x03,
    VIA_ID_DYNAMIC_KEYMAP_GET_KEYCODE = 0x04,
    VIA_ID_DYNAMIC_KEYMAP_SET_KEYCODE = 0x05,
    VIA_ID_DYNAMIC_KEYMAP_RESET       = 0x06,
    VIA_ID_CUSTOM_SET_VALUE           = 0x07,
    VIA_ID_CUSTOM_GET_VALUE           = 0x08,
    VIA_ID_CUSTOM_SAVE                = 0x09,
    VIA_ID_EEPROM_RESET               = 0x0A,
    VIA_ID_BOOTLOADER_JUMP            = 0x0B,
    VIA_ID_MACRO_GET_COUNT            = 0x0C,
    VIA_ID_MACRO_GET_BUFFER_SIZE      = 0x0D,
    VIA_ID_MACRO_GET_BUFFER           = 0x0E,
    VIA_ID_MACRO_SET_BUFFER           = 0x0F,
    VIA_ID_MACRO_RESET                = 0x10,
    VIA_ID_DYNAMIC_KEYMAP_GET_LAYERS  = 0x11,
    VIA_ID_DYNAMIC_KEYMAP_GET_BUFFER  = 0x12,
    VIA_ID_DYNAMIC_KEYMAP_SET_BUFFER  = 0x13,
    VIA_ID_UNHANDLED                  = 0xFF,
};

/* open-sk61 extension to GET_KEYBOARD_VALUE: the 8-byte model record that CDBoot keeps
 * in the app header page. */
#define VIA_VALUE_MODEL_RECORD 0x80
#define MODEL_RECORD_ADDR      0x2900UL
#define MODEL_RECORD_SIZE      8U

/* Custom VIA channels:
 *   Channel 3 (qmk_rgb_matrix): 1=brightness, 2=effect, 3=speed, 4=color(H,S), 5=caps_color(H,S)
 *   Channel 4 (Tap-Hold):       1=tapping_term_ms (u16 big-endian)
 */
static uint32_t g_layout_options = 0;

void via_process_packet(uint8_t data[RAW_EPSIZE]) {
    uint8_t cmd = data[0];

    switch (cmd) {
        case VIA_ID_GET_PROTOCOL_VERSION:
            data[1] = 0x00;
            data[2] = 0x0C; /* VIA protocol v12 */
            break;

        case VIA_ID_GET_KEYBOARD_VALUE:
            switch (data[1]) {
                case 0x01: { /* id_uptime */
                    uint32_t up = timer_read_ms();
                    data[2] = (uint8_t)(up >> 24);
                    data[3] = (uint8_t)(up >> 16);
                    data[4] = (uint8_t)(up >> 8);
                    data[5] = (uint8_t)(up & 0xFF);
                    break;
                }
                case 0x02: /* id_layout_options */
                    data[2] = (uint8_t)(g_layout_options >> 24);
                    data[3] = (uint8_t)(g_layout_options >> 16);
                    data[4] = (uint8_t)(g_layout_options >> 8);
                    data[5] = (uint8_t)(g_layout_options & 0xFF);
                    break;
                case 0x03: /* id_switch_matrix_state (live VIA Key Tester) */
                    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
                        uint16_t row = matrix_get_row(r);
                        data[2 + r * 2]     = (uint8_t)(row >> 8);
                        data[2 + r * 2 + 1] = (uint8_t)(row & 0xFF);
                    }
                    break;
                case 0x04: /* id_firmware_version */
                    data[2] = 0; data[3] = 0; data[4] = 2; data[5] = 0;
                    break;
                case VIA_VALUE_MODEL_RECORD: {
                    const volatile uint8_t *rec = (const volatile uint8_t *)MODEL_RECORD_ADDR;
                    for (uint8_t i = 0; i < MODEL_RECORD_SIZE; i++) {
                        data[2 + i] = rec[i];
                    }
                    break;
                }
                default:
                    data[0] = VIA_ID_UNHANDLED;
                    break;
            }
            break;

        case VIA_ID_SET_KEYBOARD_VALUE:
            if (data[1] == 0x02) {
                g_layout_options = ((uint32_t)data[2] << 24) | ((uint32_t)data[3] << 16) |
                                   ((uint32_t)data[4] << 8)  | (uint32_t)data[5];
            } else {
                data[0] = VIA_ID_UNHANDLED;
            }
            break;

        case VIA_ID_DYNAMIC_KEYMAP_GET_KEYCODE: {
            uint16_t kc = keymap_get_keycode(data[1], data[2], data[3]);
            data[4] = (uint8_t)(kc >> 8);
            data[5] = (uint8_t)(kc & 0xFF);
            break;
        }

        case VIA_ID_DYNAMIC_KEYMAP_SET_KEYCODE: {
            uint16_t kc = ((uint16_t)data[4] << 8) | data[5];
            keymap_set_keycode(data[1], data[2], data[3], kc);
            storage_mark_dirty();
            break;
        }

        case VIA_ID_DYNAMIC_KEYMAP_RESET:
            keymap_reset_defaults();
            storage_mark_dirty();
            break;

        case VIA_ID_EEPROM_RESET:
            keymap_reset_defaults();
            macro_reset();
            rgb_reset_defaults();
            storage_mark_dirty();
            break;

        case VIA_ID_DYNAMIC_KEYMAP_GET_LAYERS:
            data[1] = KEYMAP_LAYERS;
            break;

        case VIA_ID_DYNAMIC_KEYMAP_GET_BUFFER: {
            uint16_t offset = ((uint16_t)data[1] << 8) | data[2];
            uint8_t  size   = data[3];
            if (size > 28) size = 28;
            for (uint8_t i = 0; i < size; i += 2) {
                uint16_t idx   = (uint16_t)((offset + i) / 2U);
                uint8_t  layer = (uint8_t)(idx / (MATRIX_ROWS * MATRIX_COLS));
                uint16_t rem   = (uint16_t)(idx % (MATRIX_ROWS * MATRIX_COLS));
                uint8_t  row   = (uint8_t)(rem / MATRIX_COLS);
                uint8_t  col   = (uint8_t)(rem % MATRIX_COLS);
                uint16_t kc    = keymap_get_keycode(layer, row, col);
                data[4 + i] = (uint8_t)(kc >> 8);
                if (i + 1 < size) data[4 + i + 1] = (uint8_t)(kc & 0xFF);
            }
            break;
        }

        case VIA_ID_DYNAMIC_KEYMAP_SET_BUFFER: {
            uint16_t offset = ((uint16_t)data[1] << 8) | data[2];
            uint8_t  size   = data[3];
            if (size > 28) size = 28;
            for (uint8_t i = 0; i + 1 < size; i += 2) {
                uint16_t idx   = (uint16_t)((offset + i) / 2U);
                uint8_t  layer = (uint8_t)(idx / (MATRIX_ROWS * MATRIX_COLS));
                uint16_t rem   = (uint16_t)(idx % (MATRIX_ROWS * MATRIX_COLS));
                uint8_t  row   = (uint8_t)(rem / MATRIX_COLS);
                uint8_t  col   = (uint8_t)(rem % MATRIX_COLS);
                uint16_t kc    = ((uint16_t)data[4 + i] << 8) | data[4 + i + 1];
                keymap_set_keycode(layer, row, col, kc);
            }
            storage_mark_dirty();
            break;
        }

        case VIA_ID_MACRO_GET_COUNT:
            data[1] = (uint8_t)MACRO_COUNT;
            break;

        case VIA_ID_MACRO_GET_BUFFER_SIZE:
            data[1] = (uint8_t)(MACRO_BUFFER_SIZE >> 8);
            data[2] = (uint8_t)(MACRO_BUFFER_SIZE & 0xFFU);
            break;

        case VIA_ID_MACRO_GET_BUFFER: {
            uint16_t offset = ((uint16_t)data[1] << 8) | data[2];
            uint8_t  size   = data[3];
            if (size > 28) size = 28;
            macro_get_buffer(offset, &data[4], size);
            break;
        }

        case VIA_ID_MACRO_SET_BUFFER: {
            uint16_t offset = ((uint16_t)data[1] << 8) | data[2];
            uint8_t  size   = data[3];
            if (size > 28) size = 28;
            macro_set_buffer(offset, &data[4], size);
            storage_mark_dirty();
            break;
        }

        case VIA_ID_MACRO_RESET:
            macro_reset();
            storage_mark_dirty();
            break;

        case VIA_ID_CUSTOM_GET_VALUE:
            if (data[1] == 3) { /* qmk_rgb_matrix */
                switch (data[2]) {
                    case 1: data[3] = rgb_get_brightness(); break;
                    case 2: data[3] = rgb_get_mode(); break;
                    case 3: data[3] = rgb_get_speed(); break;
                    case 4: rgb_get_color(&data[3], &data[4]); break;
                    case 5: rgb_get_caps_color(&data[3], &data[4]); break;
                    default: data[0] = VIA_ID_UNHANDLED; break;
                }
            } else if (data[1] == 4 && data[2] == 1) { /* Tap-Hold */
                uint16_t tt = keymap_get_tapping_term();
                data[3] = (uint8_t)(tt >> 8);
                data[4] = (uint8_t)(tt & 0xFF);
            } else {
                data[0] = VIA_ID_UNHANDLED;
            }
            break;

        case VIA_ID_CUSTOM_SET_VALUE:
            if (data[1] == 3) { /* qmk_rgb_matrix */
                switch (data[2]) {
                    case 1: rgb_set_brightness(data[3]); break;
                    case 2: rgb_set_mode(data[3]); break;
                    case 3: rgb_set_speed(data[3]); break;
                    case 4: rgb_set_color(data[3], data[4]); break;
                    case 5: rgb_set_caps_color(data[3], data[4]); break;
                    default: data[0] = VIA_ID_UNHANDLED; break;
                }
                if (data[0] != VIA_ID_UNHANDLED) storage_mark_dirty();
            } else if (data[1] == 4 && data[2] == 1) { /* Tap-Hold */
                keymap_set_tapping_term(((uint16_t)data[3] << 8) | data[4]);
                storage_mark_dirty();
            } else {
                data[0] = VIA_ID_UNHANDLED;
            }
            break;

        case VIA_ID_CUSTOM_SAVE:
            storage_mark_dirty();
            break;

        case VIA_ID_BOOTLOADER_JUMP:
            storage_flush_if_dirty();
            reboot_to_cdboot();
            break;

        default:
            data[0] = VIA_ID_UNHANDLED;
            break;
    }
}
