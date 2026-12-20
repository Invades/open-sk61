#ifndef MATRIX_H
#define MATRIX_H

#include <stdint.h>
#include <stdbool.h>

#define MATRIX_ROWS 5
#define MATRIX_COLS 14

bool bootmagic_esc_held(void);
void matrix_init(void);
void matrix_timer3_irq(void);
bool matrix_scan(void);
uint16_t matrix_get_row(uint8_t row);

#endif /* MATRIX_H */
