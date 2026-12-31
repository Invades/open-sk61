#include "wt59f164.h"
#include "storage.h"
#include "spi_flash.h"
#include "keymap.h"
#include "macro.h"
#include "rgb.h"

#define STORAGE_MAGIC   0x534B3631UL /* "SK61" */
#define STORAGE_VERSION 3U
#define SAVE_DEBOUNCE_MS 1500UL

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t crc16;
    uint16_t tapping_term_ms;
    uint16_t reserved;
    uint16_t keymap[KEYMAP_LAYERS * MATRIX_ROWS * MATRIX_COLS];
    uint8_t  macros[MACRO_BUFFER_SIZE];
    rgb_config_t rgb;
} sk61_nv_t;

static sk61_nv_t g_nv_scratch;
static bool      g_dirty = false;
static uint32_t  g_dirty_since_ms = 0;

static uint16_t calc_crc16(const uint8_t *data, uint32_t len) {
    uint16_t crc = 0xFFFFU;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (uint8_t b = 0; b < 8; b++) {
            crc = (crc & 0x8000U) ? (uint16_t)((crc << 1) ^ 0x1021U) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

void storage_load(void) {
    spi_flash_read(STORAGE_SPI1_ADDR, (uint8_t *)&g_nv_scratch, sizeof(g_nv_scratch));
    if (g_nv_scratch.magic != STORAGE_MAGIC || g_nv_scratch.version != STORAGE_VERSION) {
        return;
    }
    uint16_t stored = g_nv_scratch.crc16;
    g_nv_scratch.crc16 = 0;
    if (calc_crc16((const uint8_t *)&g_nv_scratch, sizeof(g_nv_scratch)) != stored) {
        return;
    }

    keymap_set_tapping_term(g_nv_scratch.tapping_term_ms);
    memcpy(keymap_raw_buffer(), g_nv_scratch.keymap, sizeof(g_nv_scratch.keymap));
    memcpy(macro_raw_buffer(), g_nv_scratch.macros, sizeof(g_nv_scratch.macros));
    memcpy(rgb_raw_config(), &g_nv_scratch.rgb, sizeof(g_nv_scratch.rgb));
}

void storage_mark_dirty(void) {
    g_dirty = true;
    g_dirty_since_ms = timer_read_ms();
}

void storage_save_now(void) {
    g_dirty = false;
    memset(&g_nv_scratch, 0, sizeof(g_nv_scratch));
    g_nv_scratch.magic           = STORAGE_MAGIC;
    g_nv_scratch.version         = STORAGE_VERSION;
    g_nv_scratch.tapping_term_ms = keymap_get_tapping_term();
    memcpy(g_nv_scratch.keymap, keymap_raw_buffer(), sizeof(g_nv_scratch.keymap));
    memcpy(g_nv_scratch.macros, macro_raw_buffer(), sizeof(g_nv_scratch.macros));
    memcpy(&g_nv_scratch.rgb, rgb_raw_config(), sizeof(g_nv_scratch.rgb));
    g_nv_scratch.crc16 = 0;
    g_nv_scratch.crc16 = calc_crc16((const uint8_t *)&g_nv_scratch, sizeof(g_nv_scratch));

    /* On a flash timeout, abandon this save: settings stay live in RAM and the
     * next change retries. Re-marking dirty would stall the main loop repeatedly. */
    if (!spi_flash_erase_4k(STORAGE_SPI1_ADDR)) return;
    const uint8_t *p = (const uint8_t *)&g_nv_scratch;
    uint32_t rem = sizeof(g_nv_scratch);
    uint32_t addr = STORAGE_SPI1_ADDR;
    while (rem > 0) {
        uint32_t n = (rem > 256UL) ? 256UL : rem;
        if (!spi_flash_program_page(addr, p, n)) return;
        addr += n;
        p    += n;
        rem  -= n;
    }
}

void storage_flush_if_dirty(void) {
    if (g_dirty) {
        storage_save_now();
    }
}

void storage_task(void) {
    if (g_dirty && (uint32_t)(timer_read_ms() - g_dirty_since_ms) >= SAVE_DEBOUNCE_MS) {
        storage_save_now();
    }
}
