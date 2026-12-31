#include "wt59f164.h"
#include "spi_flash.h"

/* External SPI1 NOR Flash (U3):
 *   CS   = GPIOD2 (manual GPIO push-pull, active LOW)
 *   SCK  = GPIOD3 (SPI1 special function)
 *   MOSI = GPIOB3 (SPI1 special function)
 *   MISO = GPIOB4 (SPI1 special function)
 *   SPI1 = 0x0020_4800, CR1 = 0xA3, CR2 = 0x00C0_0000
 */

/* Upper bound on a single erase/program busy wait. Must stay well below the
 * ~8.1 s WDT window: the wait kicks the WDT once, not per poll, so a dead
 * Timer0 tick still resets to CDBoot. */
#define SPI_FLASH_BUSY_TIMEOUT_MS 1000UL

static inline void cs_low(void)  { GPIOD->BR = (1UL << 2); }
static inline void cs_high(void) { GPIOD->BS = (1UL << 2); }

static void spi1_tx_byte(uint8_t tx) {
    SPI1->CR2 |= (1UL << 23);
    SPI1->TDR  = tx;
    while (!(SPI1->ISR & (1UL << 16))) { }
}

static uint8_t spi1_rx_byte(void) {
    SPI1->CR2 |= (1UL << 22);
    SPI1->CR2 |= (1UL << 23);
    SPI1->TDR  = 0;
    while (!(SPI1->ISR & (1UL << 16))) { }
    while (!(SPI1->ISR & (1UL << 0)))  { }
    return (uint8_t)(SPI1->RDR & 0xFFUL);
}

void spi_flash_init(void) {
    /* CS = GPIOD2 push-pull HIGH */
    gpio_config_output_pp(GPIOD, 1UL << 2, true);
    delay_ms(1);

    /* Configure B3 (MOSI), B4 (MISO), D3 (SCK) as SPI1 special functions */
    GPIOB->ACT  &= ~((1UL << 3) | (1UL << 4));
    GPIOB->OEN  &= ~((1UL << 3) | (1UL << 4));
    GPIOB->OMOD &= ~((1UL << 3) | (1UL << 4));

    GPIOD->ACT  &= ~(1UL << 3);
    GPIOD->OEN  &= ~(1UL << 3);
    GPIOD->OMOD &= ~(1UL << 3);

    SPI1->CR1 = 0x000000A3UL;
    SPI1->CR2 = 0x00C00000UL;
}

void spi_flash_read(uint32_t addr, uint8_t *buf, uint32_t len) {
    cs_low();
    spi1_tx_byte(0x03);
    spi1_tx_byte((uint8_t)((addr >> 16) & 0xFF));
    spi1_tx_byte((uint8_t)((addr >> 8)  & 0xFF));
    spi1_tx_byte((uint8_t)(addr & 0xFF));
    for (uint32_t i = 0; i < len; i++) {
        buf[i] = spi1_rx_byte();
    }
    cs_high();
}

static bool spi_flash_wait_ready(void) {
    uint32_t start_ms = timer_read_ms();
    wdt_kick();
    for (;;) {
        cs_low();
        spi1_tx_byte(0x05); /* RDSR */
        uint8_t status = spi1_rx_byte();
        cs_high();
        if (!(status & 0x01U)) return true;
        if ((uint32_t)(timer_read_ms() - start_ms) >= SPI_FLASH_BUSY_TIMEOUT_MS) return false;
    }
}

static void spi_flash_write_enable(void) {
    cs_low();
    spi1_tx_byte(0x06); /* WREN */
    cs_high();
}

bool spi_flash_erase_4k(uint32_t addr) {
    if (!spi_flash_wait_ready()) return false;
    spi_flash_write_enable();
    cs_low();
    spi1_tx_byte(0x20); /* 4 KiB sector erase */
    spi1_tx_byte((uint8_t)((addr >> 16) & 0xFF));
    spi1_tx_byte((uint8_t)((addr >> 8)  & 0xFF));
    spi1_tx_byte((uint8_t)(addr & 0xFF));
    cs_high();
    return spi_flash_wait_ready();
}

bool spi_flash_program_page(uint32_t addr, const uint8_t *buf, uint32_t len) {
    if (len == 0 || len > 256) return false;
    if (!spi_flash_wait_ready()) return false;
    spi_flash_write_enable();
    cs_low();
    spi1_tx_byte(0x02); /* Page program */
    spi1_tx_byte((uint8_t)((addr >> 16) & 0xFF));
    spi1_tx_byte((uint8_t)((addr >> 8)  & 0xFF));
    spi1_tx_byte((uint8_t)(addr & 0xFF));
    for (uint32_t i = 0; i < len; i++) {
        spi1_tx_byte(buf[i]);
    }
    cs_high();
    return spi_flash_wait_ready();
}
