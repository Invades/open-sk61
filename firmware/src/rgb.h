#ifndef RGB_H
#define RGB_H

#include <stdint.h>
#include "matrix.h"

/* RGB Effects (VIA Channel 3, Value ID 2) */
enum {
    RGB_EFFECT_OFF            = 0,
    RGB_EFFECT_SOLID          = 1,
    RGB_EFFECT_BREATHING      = 2,
    RGB_EFFECT_RAINBOW_CYCLE  = 3,
    RGB_EFFECT_RAINBOW_WAVE   = 4,
    RGB_EFFECT_REACTIVE       = 5,
    RGB_EFFECT_COUNT          = 6,
};

typedef struct {
    uint8_t mode;
    uint8_t brightness;
    uint8_t speed;
    uint8_t hue;
    uint8_t sat;
    uint8_t caps_hue;
    uint8_t caps_sat;
} rgb_config_t;

void rgb_init(void);
void rgb_reset_defaults(void);
void rgb_task(void);
void rgb_timer1_irq(void);
void rgb_notify_keypress(uint8_t row, uint8_t col);

/* VIA Channel 3 (qmk_rgb_matrix standard IDs + Caps Lock color) */
void    rgb_set_brightness(uint8_t val);
uint8_t rgb_get_brightness(void);
void    rgb_set_mode(uint8_t mode);
uint8_t rgb_get_mode(void);
void    rgb_set_speed(uint8_t speed);
uint8_t rgb_get_speed(void);
void    rgb_set_color(uint8_t hue, uint8_t sat);
void    rgb_get_color(uint8_t *hue, uint8_t *sat);
void    rgb_set_caps_color(uint8_t hue, uint8_t sat);
void    rgb_get_caps_color(uint8_t *hue, uint8_t *sat);

/* Persistence accessor */
rgb_config_t *rgb_raw_config(void);

#endif /* RGB_H */
