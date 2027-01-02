#include "wt59f164.h"
#include "matrix.h"
#include "board.h"

/* Raw 14-column GPIOA samples captured by Timer3 ISR */
static volatile uint8_t g_raw_cols[MATRIX_COLS];
static volatile uint8_t g_scan_phase = 0; /* 0..27 scanning, 28 = frame ready */

/* Debounced logical 5x14 matrix (bit c of g_matrix[r] = 1 when key (r,c) pressed) */
static uint16_t g_matrix[MATRIX_ROWS];
static uint16_t g_debounce_prev[MATRIX_ROWS];
static uint8_t  g_debounce_cnt[MATRIX_ROWS][MATRIX_COLS];

#define DEBOUNCE_SCANS 2 /* ~14 ms at 7.17 ms/scan; optical switches have no contact bounce */

bool bootmagic_esc_held(void) {
    /* Runs BEFORE USB init! Uses exact optical scan polarity for Esc (Col 0, Row 0). */
    const gpio_pin_t *col = &g_board->cols[0];
    const uint32_t row_mask = 1UL << g_board->row_bit[0];
    gpio_config_output_pp(col->port, col->mask, false);
    gpio_config_input_floating(GPIOA, row_mask);

    uint8_t hits = 0;
    for (uint8_t sample = 0; sample < 8; sample++) {
        col->port->BS = col->mask;      /* Drive HIGH to illuminate Col 0 IR LEDs */
        delay_us(200);                  /* >128 us optical settle time */
        if (GPIOA->IN_DATA & row_mask) {
            hits++;
        }
        col->port->BR = col->mask;      /* Turn OFF Col 0 IR LEDs */
        delay_us(400);
    }
    return hits >= 6;
}

void matrix_init(void) {
    /* Configure all 14 column drivers as push-pull outputs, idle LOW */
    for (uint8_t c = 0; c < MATRIX_COLS; c++) {
        gpio_config_output_pp(g_board->cols[c].port, g_board->cols[c].mask, false);
        g_raw_cols[c] = 0;
    }

    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        gpio_config_input_floating(GPIOA, 1UL << g_board->row_bit[r]);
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
        const gpio_pin_t *pin = &g_board->cols[phase >> 1];
        TIMER3->MAT0A = 0x0C00UL;
        pin->port->BS = pin->mask;
        g_scan_phase = phase + 1;
    } else {
        /* Odd phase: sample GPIOA, drive column LOW, wait 384 us (0x2400 ticks) */
        uint8_t col = phase >> 1;
        TIMER3->MAT0A = 0x2400UL;
        g_raw_cols[col] = (uint8_t)(GPIOA->IN_DATA & 0xFFUL);
        g_board->cols[col].port->BR = g_board->cols[col].mask;
        g_scan_phase = phase + 1;
    }

    TIMER3->IF_OF = 0x10UL;
    TIMER3->CTL  |= 1UL;
}

bool matrix_scan(void) {
    if (g_scan_phase < (MATRIX_COLS * 2)) {
        return false;
    }

    uint16_t raw_rows[MATRIX_ROWS] = { 0 };
    for (uint8_t c = 0; c < MATRIX_COLS; c++) {
        uint8_t sample = g_raw_cols[c];
        for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
            uint8_t key = g_board->keys[r][c];
            if (key != NO_KEY && (sample & (1U << g_board->row_bit[r]))) {
                raw_rows[r] |= (uint16_t)(1U << key);
            }
        }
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
