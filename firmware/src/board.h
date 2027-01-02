#ifndef BOARD_H
#define BOARD_H

#include "wt59f164.h"
#include "matrix.h"

/* 8-byte model record that CDBoot keeps next to the application header:
 * model ID (LE32), FF FF, CRC-16. */
#define MODEL_RECORD_ADDR 0x2900UL
#define MODEL_RECORD_SIZE 8U

#define NO_KEY 0xFFU

typedef struct {
    gpio_pin_t cols[MATRIX_COLS];     /* IR emitter columns, active HIGH */
    uint8_t    row_bit[MATRIX_ROWS];  /* GPIOA sense bit of each row, HIGH = pressed */
    gpio_pin_t led_rows[MATRIX_ROWS]; /* LED row MOSFETs, active LOW */
    /* VIA column of the key at [row][electrical column], NO_KEY if there is none.
     * Empty positions have no switch stem blocking their IR beam and always read HIGH. */
    uint8_t    keys[MATRIX_ROWS][MATRIX_COLS];
    /* false: each LED driver chip drives 5 RGB LEDs plus one color of LED 0.
     * true:  each chip drives one color, and output n is the LED of the key in column n. */
    bool       led_chip_per_color;
} board_t;

extern const board_t *g_board;

/* Select the wiring from the model ID. Must run before any matrix or RGB code. */
void board_init(void);

#endif /* BOARD_H */
