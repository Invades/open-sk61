#ifndef MACRO_H
#define MACRO_H

#include <stdint.h>
#include <stdbool.h>

#define MACRO_COUNT       16U
#define MACRO_BUFFER_SIZE 512U

void macro_init(void);
void macro_reset(void);
void macro_trigger(uint8_t id);
bool macro_task(uint32_t now_ms);

/* Combine active macro HID modifiers & keys into outgoing keyboard report */
void macro_apply_to_report(uint8_t *mods, uint8_t keys[6], uint8_t *kcnt);

/* VIA buffer read/write helpers */
void macro_get_buffer(uint16_t offset, uint8_t *dst, uint8_t size);
void macro_set_buffer(uint16_t offset, const uint8_t *src, uint8_t size);

/* Persistence accessors */
uint8_t *macro_raw_buffer(void);

#endif /* MACRO_H */
