#include "wt59f164.h"
#include "rgb.h"
#include "usb.h"
#include "board.h"

/* 3x daisy-chained SM16159S LED drivers (U4, U5, U6):
 *   SDI  = GPIOB12 (open-drain)
 *   DCLK = GPIOB13 (open-drain)
 *   LE   = GPIOB14 (open-drain)
 *   SDO  = GPIOB15 (input pull-up, readback echoes 0x0030)
 *   GCLK = GPIOB6  (Timer2 hardware clock output)
 *   PWR  = GPIOB8  (push-pull, HIGH = LED rail enabled)
 *   5 active-LOW open-drain row MOSFETs (board_t.led_rows).
 *
 * PCB LED-to-chip channel mapping (boards without led_chip_per_color):
 *   Each row has 16 LED slots (0..15) x 3 colors (R, G, B) = 48 channels:
 *     - Slot 0:      U4=LED0.R, U5=LED0.G, U6=LED0.B  (shifted first!)
 *     - Slots 1..15: U4 drives LEDs 1..5 (R/G/B),
 *                    U5 drives LEDs 6..10 (R/G/B),
 *                    U6 drives LEDs 11..15 (R/G/B),
 *                    shifted as led_hi=15..11, color=B,G,R!
 *   NOTE: Never touch GPIOA14/A15 or clear JTAG_EN.
 */

#define PIN_SDI     (1UL << 12)
#define PIN_DCLK    (1UL << 13)
#define PIN_LE      (1UL << 14)
#define PIN_SDO     (1UL << 15)
#define PIN_GCLK    (1UL << 6)
#define PIN_PWR     (1UL << 8)

/* Active framebuffer rendered by rgb_task() and shifted by Timer1 ISR:
 * g_fb[row][col][0..2] = { R, G, B } (0..255) */
static uint8_t g_fb[MATRIX_ROWS][16][3];

/* Persistent RGB configuration (saved in SPI1 U3 0xFF000) */
static rgb_config_t g_cfg;

/* Per-key reactive heat decay (0..255) */
static uint8_t g_reactive[MATRIX_ROWS][MATRIX_COLS];

/* Runtime state */
static uint8_t  g_cur_row = 0;
static bool     g_rgb_ready = false;
static uint32_t g_last_anim_ms = 0;
static uint16_t g_anim_phase = 0;

static inline void sdi_set(bool v) {
    if (v) { GPIOB->BS = PIN_SDI; (void)GPIOB->BS; }
    else   { GPIOB->BR = PIN_SDI; (void)GPIOB->BR; }
}
static inline void dclk_hi(void) { GPIOB->BS = PIN_DCLK; }
static inline void dclk_lo(void) { GPIOB->BR = PIN_DCLK; }
static inline void le_hi(void)   { GPIOB->BS = PIN_LE; }
static inline void le_lo(void)   { GPIOB->BR = PIN_LE; }

static void hsv_to_rgb(uint8_t h, uint8_t s, uint8_t v, uint8_t *r, uint8_t *g, uint8_t *b) {
    if (s == 0) {
        *r = v; *g = v; *b = v;
        return;
    }
    uint8_t region = (uint8_t)(h / 43U);
    uint8_t rem    = (uint8_t)((h - region * 43U) * 6U);
    uint8_t p = (uint8_t)(((uint16_t)v * (255U - s)) >> 8);
    uint8_t q = (uint8_t)(((uint16_t)v * (255U - (((uint16_t)s * rem) >> 8))) >> 8);
    uint8_t t = (uint8_t)(((uint16_t)v * (255U - (((uint16_t)s * (255U - rem)) >> 8))) >> 8);

    switch (region) {
        case 0:  *r = v; *g = t; *b = p; break;
        case 1:  *r = q; *g = v; *b = p; break;
        case 2:  *r = p; *g = v; *b = t; break;
        case 3:  *r = p; *g = q; *b = v; break;
        case 4:  *r = t; *g = p; *b = v; break;
        default: *r = v; *g = p; *b = q; break;
    }
}

static void sm_pulse_le(uint8_t clks) {
    dclk_lo();
    le_hi();
    for (uint8_t i = 0; i < clks; i++) {
        dclk_lo();
        dclk_hi();
    }
    dclk_lo();
    le_lo();
}

static void sm_write_config(const uint16_t cfg[3]) {
    le_lo();
    for (int chip = 2; chip >= 0; chip--) {
        uint16_t w = cfg[chip];
        for (int b = 15; b >= 0; b--) {
            dclk_lo();
            if (chip == 0 && b == 3) le_hi();
            sdi_set((w >> b) & 1U);
            dclk_hi();
        }
    }
    le_lo();
}

static void sm_read_sdo(uint16_t out[3]) {
    /* 5 DCLK pulses with LE HIGH (Read Config cmd), then clock out 48 bits */
    sm_pulse_le(5);
    out[0] = out[1] = out[2] = 0;
    for (int chip = 2; chip >= 0; chip--) {
        uint16_t w = 0;
        for (int b = 15; b >= 0; b--) {
            dclk_hi();
            dclk_lo();
            if (GPIOB->IN_DATA & PIN_SDO) {
                w |= (uint16_t)(1U << b);
            }
        }
        out[chip] = w;
    }
    dclk_lo();
}

/* Shift one 48-bit group (w2 -> U6, w1 -> U5, w0 -> U4) with LE HIGH on final bit */
static inline void sm_shift_triple(uint16_t w2, uint16_t w1, uint16_t w0) {
    for (int b = 15; b >= 0; b--) {
        dclk_lo();
        sdi_set((w2 >> b) & 1U);
        dclk_hi();
    }
    for (int b = 15; b >= 0; b--) {
        dclk_lo();
        sdi_set((w1 >> b) & 1U);
        dclk_hi();
    }
    for (int b = 15; b >= 1; b--) {
        dclk_lo();
        sdi_set((w0 >> b) & 1U);
        dclk_hi();
    }
    dclk_lo();
    le_hi();
    sdi_set(w0 & 1U);
    dclk_hi();
    le_lo();
}

static void sm_shift_row(const uint16_t buf[48]) {
    /* Interleaved 3-chip shift sequence:
     *   buf[3*k + 0] = LED k Red, buf[3*k + 1] = LED k Green, buf[3*k + 2] = LED k Blue
     *   1) Shift LED 0 across (U6=B, U5=G, U4=R).
     *   2) For led_hi = 15 down to 11, color = 2(B), 1(G), 0(R):
     *      Shift (U6=LED[led_hi], U5=LED[led_hi-5], U4=LED[led_hi-10]). */
    le_lo();
    sm_shift_triple(buf[2], buf[1], buf[0]);

    for (int led_hi = 15; led_hi >= 11; led_hi--) {
        for (int c = 2; c >= 0; c--) {
            uint16_t w2 = buf[3 * led_hi + c];
            uint16_t w1 = buf[3 * (led_hi - 5) + c];
            uint16_t w0 = buf[3 * (led_hi - 10) + c];
            sm_shift_triple(w2, w1, w0);
        }
    }
}

/* led_chip_per_color boards: U6=B, U5=G, U4=R, output 15 first. Output n lights the key in
 * electrical column n, whose color is at LED slot (VIA column + 1). Slot 0 is always dark. */
static void sm_shift_row_per_color(const uint16_t buf[48], const uint8_t keys[MATRIX_COLS]) {
    le_lo();
    for (int out = 15; out >= 0; out--) {
        uint8_t key = (out < MATRIX_COLS) ? keys[out] : NO_KEY;
        const uint16_t *led = &buf[(key != NO_KEY) ? 3 * (key + 1) : 0];
        sm_shift_triple(led[2], led[1], led[0]);
    }
}

void rgb_reset_defaults(void) {
    g_cfg.mode       = RGB_EFFECT_OFF;
    g_cfg.brightness = 140;
    g_cfg.speed      = 128;
    g_cfg.hue        = 135; /* Cyan */
    g_cfg.sat        = 255;
    g_cfg.caps_hue   = 0;   /* Pure Red */
    g_cfg.caps_sat   = 255;
    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            g_reactive[r][c] = 0;
        }
    }
}

void rgb_init(void) {
    /* 1. Power enable rail (GPIOB8 HIGH) */
    gpio_config_output_pp(GPIOB, PIN_PWR, true);

    /* 2. SM16159S serial bus (B12/B13/B14 open-drain, B15 pull-up input) */
    gpio_config_output_od(GPIOB, PIN_SDI | PIN_DCLK | PIN_LE, false);
    gpio_config_input_pullup(GPIOB, PIN_SDO);

    /* 3. Five active-LOW row MOSFETs initialized OFF (HIGH) */
    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        gpio_config_output_od(g_board->led_rows[r].port, g_board->led_rows[r].mask, true);
    }

    /* 4. Timer2 GCLK output on GPIOB6 */
    GPIOB->ACT &= ~PIN_GCLK;
    TIMER2->CTL   = 0;
    TIMER2->MCTL  = 3UL;
    TIMER2->MOCTL = 1UL;
    TIMER2->MAT0A = 0UL;
    TIMER2->CTL   = (1UL << 7);
    TIMER2->CTL   = (1UL << 0);
    TIMER2->CTL  |= (1UL << 15);

    /* 5. SM16159S initialization sequence */
    delay_ms(100);
    sm_pulse_le(5); /* Pre-active / sync */
    delay_ms(100);

    const uint16_t cfg[3] = { 0x0030, 0x0030, 0x0030 };
    uint16_t rb[3] = { 0 };
    for (uint8_t tries = 0; tries < 5; tries++) {
        delay_us(20);
        sm_pulse_le(14); /* Config write enable */
        sm_write_config(cfg);
        sm_read_sdo(rb);
        if (rb[0] == 0x0030 && rb[1] == 0x0030 && rb[2] == 0x0030) {
            break;
        }
    }

    g_last_anim_ms = timer_read_ms();
    g_rgb_ready = true;
    rgb_task();

    /* 6. Start Timer1 @ 1.667 ms (0x9C40 ticks @ 24 MHz = 120 Hz across 5 rows) */
    TIMER1->CTL    = 0;
    TIMER1->COUNT  = 0;
    TIMER1->PSCL   = 0;
    TIMER1->MAT0A  = 0x9C40UL;
    TIMER1->MOCTL  = 1UL;
    TIMER1->INT_EN = 0x10UL;
    TIMER1->IF_OF  = 0x10UL;
    TIMER1->CTL    = (1UL << 7);
    TIMER1->CTL    = (1UL << 0);
    TIMER1->CTL   |= (1UL << 15);
    INT0_0_ENABLE |= INT0_TIMER1_BIT;
}

void rgb_notify_keypress(uint8_t row, uint8_t col) {
    if (row < MATRIX_ROWS && col < MATRIX_COLS) {
        g_reactive[row][col] = 255;
    }
}

static void compute_key_rgb(uint8_t r, uint8_t mcol, uint8_t led_col, uint8_t phase8,
                            uint8_t *R, uint8_t *G, uint8_t *B) {
    if (g_cfg.mode == RGB_EFFECT_OFF || g_cfg.brightness == 0) {
        *R = *G = *B = 0;
        return;
    }
    if (g_cfg.mode == RGB_EFFECT_SOLID) {
        hsv_to_rgb(g_cfg.hue, g_cfg.sat, 255, R, G, B);
    } else if (g_cfg.mode == RGB_EFFECT_BREATHING) {
        uint8_t tri = (phase8 < 128U) ? (uint8_t)(phase8 * 2U)
                                      : (uint8_t)((255U - phase8) * 2U);
        if (tri < 16U) tri = 16U;
        hsv_to_rgb(g_cfg.hue, g_cfg.sat, tri, R, G, B);
    } else if (g_cfg.mode == RGB_EFFECT_RAINBOW_CYCLE) {
        hsv_to_rgb(phase8, 255, 255, R, G, B);
    } else if (g_cfg.mode == RGB_EFFECT_RAINBOW_WAVE) {
        uint8_t h = (uint8_t)(phase8 - led_col * 16U - r * 12U);
        hsv_to_rgb(h, 255, 255, R, G, B);
    } else { /* RGB_EFFECT_REACTIVE: all LEDs off except pressed/fading keys */
        uint8_t heat = g_reactive[r][mcol];
        if (heat == 0) {
            *R = *G = *B = 0;
        } else {
            hsv_to_rgb(g_cfg.hue, g_cfg.sat, heat, R, G, B);
        }
    }
}

void rgb_task(void) {
    if (!g_rgb_ready) return;
    uint32_t now = timer_read_ms();
    if ((uint32_t)(now - g_last_anim_ms) < 16U) return; /* ~60 FPS animation update */
    g_last_anim_ms = now;

    uint16_t step = (uint16_t)(1U + (g_cfg.speed >> 4));
    g_anim_phase = (uint16_t)(g_anim_phase + step);
    uint8_t phase8 = (uint8_t)(g_anim_phase >> 2);

    /* Keep held keys at full brightness and smoothly decay released keys to 0 */
    if (g_cfg.mode == RGB_EFFECT_REACTIVE) {
        uint8_t dec = (uint8_t)(2U + (g_cfg.speed >> 4));
        for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
            uint16_t row_bits = matrix_get_row(r);
            for (uint8_t c = 0; c < MATRIX_COLS; c++) {
                if (row_bits & (uint16_t)(1U << c)) {
                    g_reactive[r][c] = 255;
                } else {
                    uint8_t heat = g_reactive[r][c];
                    if (heat > 0) {
                        g_reactive[r][c] = (heat > dec) ? (uint8_t)(heat - dec) : 0U;
                    }
                }
            }
        }
    }

    /* Physical LED mapping:
     *   Physical LED columns are 1-indexed (1..14) corresponding to matrix_col = led_col - 1 (0..13):
     *     Row 0: LEDs 1..14 (Esc..Backspace)
     *     Row 1: LEDs 1..14 (Tab..\)
     *     Row 2: LEDs 1..13 (Caps..Enter)
     *     Row 3: LEDs 1..11, 13 (LShift../, RShift)
     *     Row 4: LEDs 1,2,3 (LCtrl,LGUI,LAlt), 4/6/8 (Space), 10..13 (RAlt,App,RCtrl,Fn) */
    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        g_fb[r][0][0] = g_fb[r][0][1] = g_fb[r][0][2] = 0;
        g_fb[r][15][0] = g_fb[r][15][1] = g_fb[r][15][2] = 0;

        for (uint8_t led_col = 1; led_col <= 14; led_col++) {
            uint8_t mcol = (uint8_t)(led_col - 1U);
            /* On Row 4, Spacebar (matrix col 5) spans LEDs 4, 6, and 8 */
            if (r == 4 && (led_col == 4 || led_col == 6 || led_col == 8)) {
                mcol = 5;
            }
            uint8_t R = 0, G = 0, B = 0;
            compute_key_rgb(r, mcol, led_col, phase8, &R, &G, &B);
            g_fb[r][led_col][0] = R;
            g_fb[r][led_col][1] = G;
            g_fb[r][led_col][2] = B;
        }
    }
}

void rgb_timer1_irq(void) {
    if (!(TIMER1->IF_OF & 0x10UL)) return;
    TIMER1->CTL &= ~1UL;
    TIMER1->COUNT = 0;
    TIMER1->IF_OF = 0x10UL;

    if (!g_rgb_ready) {
        TIMER1->CTL = (1UL << 0);
        TIMER1->CTL |= (1UL << 15);
        return;
    }

    uint8_t prev = g_cur_row;
    uint8_t next = (uint8_t)((prev + 1U) % MATRIX_ROWS);
    g_cur_row = next;

    uint16_t buf[48];
    uint16_t scale = (g_cfg.mode != RGB_EFFECT_OFF) ? (uint16_t)g_cfg.brightness : 0U;
    bool row_nonzero = false;
    for (uint8_t col = 0; col < 16; col++) {
        uint16_t r_ch = (uint16_t)g_fb[next][col][0] * scale; /* R */
        uint16_t g_ch = (uint16_t)g_fb[next][col][1] * scale; /* G */
        uint16_t b_ch = (uint16_t)g_fb[next][col][2] * scale; /* B */
        buf[col * 3 + 0] = r_ch;
        buf[col * 3 + 1] = g_ch;
        buf[col * 3 + 2] = b_ch;
        if (r_ch | g_ch | b_ch) {
            row_nonzero = true;
        }
    }

    /* CapsLock indicator: ALWAYS illuminates CapsLock LED (Row 2, LED col 1)
     * in g_cfg.caps_hue/caps_sat (default pure red), even if RGB is Off or brightness is 0! */
    bool caps_override = (next == 2) && ((usb_get_kbd_leds() & 0x02U) != 0);
    if (caps_override) {
        uint8_t cr = 0, cg = 0, cb = 0;
        hsv_to_rgb(g_cfg.caps_hue, g_cfg.caps_sat, 255, &cr, &cg, &cb);
        uint16_t cscale = (scale >= 160U) ? scale : 160U;
        buf[1 * 3 + 0] = (uint16_t)cr * cscale;
        buf[1 * 3 + 1] = (uint16_t)cg * cscale;
        buf[1 * 3 + 2] = (uint16_t)cb * cscale;
    }

    if (g_board->led_chip_per_color) {
        sm_shift_row_per_color(buf, g_board->keys[next]);
    } else {
        sm_shift_row(buf);
    }
    /* Turn OFF previous row (HIGH), brief blank, 3-DCLK VSYNC, turn ON next row (LOW)
     * ONLY when at least one LED on this row is lit (prevents shorted column sinks
     * from glowing on dark rows!). */
    g_board->led_rows[prev].port->BS = g_board->led_rows[prev].mask;
    for (volatile int d = 0; d < 16; d++) { }
    sm_pulse_le(3);
    if (row_nonzero || caps_override) {
        g_board->led_rows[next].port->BR = g_board->led_rows[next].mask;
    }

    TIMER1->CTL = (1UL << 0);
    TIMER1->CTL |= (1UL << 15);
}

/* VIA Channel 3 accessors */
void    rgb_set_brightness(uint8_t val) { g_cfg.brightness = val; }
uint8_t rgb_get_brightness(void)        { return g_cfg.brightness; }
void    rgb_set_mode(uint8_t mode)      { if (mode < RGB_EFFECT_COUNT) g_cfg.mode = mode; }
uint8_t rgb_get_mode(void)              { return g_cfg.mode; }
void    rgb_set_speed(uint8_t speed)    { g_cfg.speed = speed; }
uint8_t rgb_get_speed(void)             { return g_cfg.speed; }
void    rgb_set_color(uint8_t h, uint8_t s) { g_cfg.hue = h; g_cfg.sat = s; }
void    rgb_get_color(uint8_t *h, uint8_t *s) { *h = g_cfg.hue; *s = g_cfg.sat; }
void    rgb_set_caps_color(uint8_t h, uint8_t s) { g_cfg.caps_hue = h; g_cfg.caps_sat = s; }
void    rgb_get_caps_color(uint8_t *h, uint8_t *s) { *h = g_cfg.caps_hue; *s = g_cfg.caps_sat; }

rgb_config_t *rgb_raw_config(void) {
    return &g_cfg;
}
