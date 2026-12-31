#ifndef SPI_FLASH_H
#define SPI_FLASH_H

#include <stdbool.h>
#include <stdint.h>

void spi_flash_init(void);
void spi_flash_read(uint32_t addr, uint8_t *buf, uint32_t len);
/* Both return false if the chip stays busy past the timeout. */
bool spi_flash_erase_4k(uint32_t addr);
bool spi_flash_program_page(uint32_t addr, const uint8_t *buf, uint32_t len);

#endif /* SPI_FLASH_H */
