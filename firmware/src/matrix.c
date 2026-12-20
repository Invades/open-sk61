#include "wt59f164.h"
#include "matrix.h"

/* Exact 14 optical column selectors from SK61 1.15 table at 0xEE1C
 * Columns drive NPN/transistor IR emitter rails active-HIGH (+0x20),
 * idle LOW (+0x1C). */
static const gpio_pin_t g_col_pins[MATRIX_COLS] = {
    { GPIOB, 1UL << 7  }, /* Col  0: B7  (LCtrl, LShift, Caps, Tab, Esc) */
    { GPIOB, 1UL << 5  }, /* Col  1: B5  (LGUI, Z, A, Q, 1) */
    { GPIOC, 1UL << 6  }, /* Col  2: C6  (LAlt, X, S, W, 2) */
    { GPIOC, 1UL << 7  }, /* Col  3: C7  (-, C, D, E, 3) */
    { GPIOC, 1UL << 8  }, /* Col  4: C8  (-, V, F, R, 4) */
    { GPIOC, 1UL << 9  }, /* Col  5: C9  (Space, B, G, T, 5) */
    { GPIOA, 1UL << 8  }, /* Col  6: A8  (-, N, H, Y, 6) */
    { GPIOC, 1UL << 12 }, /* Col  7: C12 (-, M, J, U, 7) */
    { GPIOC, 1UL << 11 }, /* Col  8: C11 (-, Comma, K, I, 8) */
    { GPIOA, 1UL << 13 }, /* Col  9: A13 (RAlt, Period, L, O, 9) */
    { GPIOB, 1UL << 9  }, /* Col 10: B9  (App, Slash, Semicolon, P, 0) */
    { GPIOC, 1UL << 0  }, /* Col 11: C0  (RCtrl, -, Quote, LBracket, Minus) */
    { GPIOC, 1UL << 1  }, /* Col 12: C1  (Fn, RShift, Enter, RBracket, Equal) */
    { GPIOC, 1UL << 2  }, /* Col 13: C2  (-, -, -, Backslash, Backspace) */
};

/* Active optical sense bits on GPIOA:
 *   Row 0 (top number row: Esc, 1..0, -, =, Bksp) -> GPIOA7
 *   Row 1 (Tab, Q..P, [, ], \)                    -> GPIOA6
 *   Row 2 (Caps, A..;, ', Enter)                  -> GPIOA5
 *   Row 3 (LShift, Z../, RShift)                  -> GPIOA4
 *   Row 4 (LCtrl, LGUI, LAlt, Space, RAlt, App, RCtrl, Fn) -> GPIOA3 */
static const uint8_t g_row_bit[MATRIX_ROWS] = { 7, 6, 5, 4, 3 };

/* Raw 14-column GPIOA samples captured by Timer3 ISR */
static volatile uint8_t g_raw_cols[MATRIX_COLS];
static volatile uint8_t g_scan_phase = 0; /* 0..27 scanning, 28 = frame ready */

/* Debounced logical 5x14 matrix (bit c of g_matrix[r] = 1 when key (r,c) pressed) */
static uint16_t g_matrix[MATRIX_ROWS];
static uint16_t g_debounce_prev[MATRIX_ROWS];
static uint8_t  g_debounce_cnt[MATRIX_ROWS][MATRIX_COLS];

#define DEBOUNCE_SCANS 2 /* ~14 ms at 7.17 ms/scan; optical switches have no contact bounce */

bool bootmagic_esc_held(void) {
    /* Runs BEFORE USB init! Uses exact optical scan polarity for Esc (Col 0 = B7, Row 0 = A7). */
    gpio_config_output_pp(GPIOB, 1UL << 7, false);
    gpio_config_input_floating(GPIOA, 1UL << 7);

    uint8_t hits = 0;
    for (uint8_t sample = 0; sample < 8; sample++) {
        GPIOB->BS = (1UL << 7);         /* Drive B7 HIGH to illuminate Col 0 IR LEDs */
        delay_us(200);                  /* >128 us optical settle time */
        if (GPIOA->IN_DATA & (1UL << 7)) {
            hits++;
        }
        GPIOB->BR = (1UL << 7);         /* Turn OFF Col 0 IR LEDs */
        delay_us(400);
    }
    return hits >= 6;
}

void matrix_init(void) {
    /* Configure all 14 column drivers as push-pull outputs, idle LOW */
    for (uint8_t c = 0; c < MATRIX_COLS; c++) {
        gpio_config_output_pp(g_col_pins[c].port, g_col_pins[c].mask, false);
        g_raw_cols[c] = 0;
    }
    /* Configure GPIOA[3..7] as floating digital inputs */
    gpio_config_input_floating(GPIOA, 0xF8UL);

    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        g_matrix[r] = 0;
        g_debounce_prev[r] = 0;
        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            g_debounce_cnt[r][c] = 0;
        }
    }

    g_scan_phase = 0;

    /* Start Timer3 (0x202800) */
    TIMER3->CTL    = 0;
    TIMER3->COUNT  = 0;
    TIMER3->PSCL   = 0;
    TIMER3->MAT0A  = 0x0C00UL;          /* First phase: 128 us */
    TIMER3->MOCTL  = 1UL;
    TIMER3->INT_EN = 0x10UL;
    TIMER3->IF_OF  = 0x10UL;
    TIMER3->CTL    = (1UL << 7);
    TIMER3->CTL    = (1UL << 0) | (1UL << 15);
    INT0_0_ENABLE |= INT0_TIMER3_BIT;
}

void matrix_timer3_irq(void) {
    if (!(TIMER3->IF_OF & 0x10UL)) {
        return;
    }
    TIMER3->CTL  &= ~1UL;
    TIMER3->COUNT = 0;

    uint8_t phase = g_scan_phase;
    if (phase >= (MATRIX_COLS * 2)) {
        /* Waiting for main loop to consume completed scan */
        TIMER3->MAT0A = 0x3000UL;
    } else if ((phase & 1U) == 0U) {
        /* Even phase: drive column HIGH for 128 us (0x0C00 ticks @ 24 MHz) */
        uint8_t col = phase >> 1;
        TIMER3->MAT0A = 0x0C00UL;
        g_col_pins[col].port->BS = g_col_pins[col].mask;
        g_scan_phase = phase + 1;
    } else {
        /* Odd phase: sample GPIOA, drive column LOW, wait 384 us (0x2400 ticks) */
        uint8_t col = phase >> 1;
        TIMER3->MAT0A = 0x2400UL;
        g_raw_cols[col] = (uint8_t)(GPIOA->IN_DATA & 0xFFUL);
        g_col_pins[col].port->BR = g_col_pins[col].mask;
        g_scan_phase = phase + 1;
    }

    TIMER3->IF_OF = 0x10UL;
    TIMER3->CTL  |= 1UL;
}

/* Exact 61-key populated switch bitmask (sk61-1.15-matrix.csv):
 * Unpopulated PCB slots have no switch stem blocking their optical IR beam
 * and therefore permanently read HIGH if unmasked. */
static const uint16_t g_populated_mask[MATRIX_ROWS] = {
    0x3FFFU, /* Row 0: cols 0..13 (14 keys) */
    0x3FFFU, /* Row 1: cols 0..13 (14 keys) */
    0x1FFFU, /* Row 2: cols 0..12 (13 keys; col 13 empty) */
    0x17FFU, /* Row 3: cols 0..10, 12 (12 keys; cols 11, 13 empty) */
    0x1E27U, /* Row 4: cols 0,1,2,5,9,10,11,12 (8 keys; cols 3,4,6,7,8,13 empty) */
};

bool matrix_scan(void) {
    if (g_scan_phase < (MATRIX_COLS * 2)) {
        return false;
    }

    uint16_t raw_rows[MATRIX_ROWS] = { 0 };
    for (uint8_t c = 0; c < MATRIX_COLS; c++) {
        uint8_t sample = g_raw_cols[c];
        for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
            if (sample & (1U << g_row_bit[r])) {
                raw_rows[r] |= (uint16_t)(1U << c);
            }
        }
    }
    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        raw_rows[r] &= g_populated_mask[r];
    }

    /* Release Timer3 to start the next scan immediately */
    g_scan_phase = 0;

    bool changed = false;
    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            uint16_t bit = (uint16_t)(1U << c);
            bool now = (raw_rows[r] & bit) != 0;
            bool cur = (g_matrix[r] & bit) != 0;
            if (now == cur) {
                g_debounce_cnt[r][c] = 0;
            } else {
                if (++g_debounce_cnt[r][c] >= DEBOUNCE_SCANS) {
                    g_debounce_cnt[r][c] = 0;
                    if (now) g_matrix[r] |= bit;
                    else     g_matrix[r] &= (uint16_t)~bit;
                    changed = true;
                }
            }
        }
        g_debounce_prev[r] = raw_rows[r];
    }
    return changed;
}

uint16_t matrix_get_row(uint8_t row) {
    return (row < MATRIX_ROWS) ? g_matrix[row] : 0;
}
