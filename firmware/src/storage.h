#ifndef STORAGE_H
#define STORAGE_H

#include <stdint.h>
#include <stdbool.h>

/* Reserved top 4 KiB sector of external 1 MiB SPI1 NOR flash (U3),
 * keeping all factory storage sectors (0x00000..0xE0000) untouched. */
#define STORAGE_SPI1_ADDR 0x0FF000UL

void storage_load(void);
void storage_mark_dirty(void);
void storage_save_now(void);
void storage_flush_if_dirty(void);
void storage_task(void);

#endif /* STORAGE_H */
