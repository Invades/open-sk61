#include "wt59f164.h"

/* Freestanding memset/memcpy required by GCC even with -fno-builtin */
void *memset(void *dst, int c, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    while (n--) *p++ = (uint8_t)c;
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}

/* Exact 1.000 ms timebase driven by Timer0 @ 24 MHz (MAT0A = 23999) */
static volatile uint32_t g_ticks_ms = 0;

void wdt_arm_safe(void) {
    /* Keep BMIA armed in SRAM mailbox so any WDT timeout recovers to CDBoot! */
    BOOT_MAILBOX = BOOT_MAGIC_CDBOOT;
    WDT_CTL = WDT_CTL_DISABLE;
    WDT_DET = 0;
    WDT_RST = 4; /* 1xx = ~8.1 seconds on 128 kHz internal RC */
    WDT_CTL = WDT_CTL_RC128K;
}

void wdt_kick(void) {
    /* Writing WDT_RST clears the WDT counter (datasheet p. 131). */
    WDT_RST = 4;
}

static void __attribute__((noreturn)) reboot_with_magic(uint32_t magic) {
    irq_disable();
    /* Disconnect USB DP pull-up cleanly before reset */
    USB_SIEI &= ~(1UL << 1);
    BOOT_MAILBOX = magic;
    WDT_DET = 0;
    WDT_RST = 2; /* ~33 ms reset */
    WDT_CTL = 0;
    for (;;) {
        __asm__ volatile("nop");
    }
}

void reboot_to_cdboot(void) {
    reboot_with_magic(BOOT_MAGIC_CDBOOT);
}

void reboot_to_isp(void) {
    reboot_with_magic(BOOT_MAGIC_ISP);
}

void sys_clock_init(void) {
    /* 16 MHz XTAL -> 48 MHz USB PLL (0x2117) -> 24 MHz MCU_CLK (MUX=3).
     * IMPORTANT: Preserve SYS_CLK_JTAG_EN (bit 2) so 2-wire JTAG stays active! */
    SYS_OPTION1 |= (1UL << 1);          /* HSEON = 1 */
    SYS_OPTION1 &= ~(0x7UL << 2);       /* HSE_CLK_SEL = 000 (16-18 MHz band) */
    for (volatile uint32_t i = 0; i < 10000; i++) { }

    SYS_USBPLL_CTRL = 0x2117UL;         /* 16 MHz * 24 / (2 * 4) = 48 MHz */
    for (volatile uint32_t i = 0; i < 1000; i++) { }

    SYS_HSE_CLK_MUX = 3UL;              /* USB_PLL / 2 = 24 MHz */
    SYS_CLOCK_SELECT |= (SYS_CLK_SW_HSE | SYS_CLK_JTAG_EN);
}

void timer0_init(void) {
    /* 16-bit up-counter @ 24 MHz, match at 23999 (exact 1.000 ms tick) */
    TIMER0->CTL    = 0;
    TIMER0->COUNT  = 0;
    TIMER0->PSCL   = 0;
    TIMER0->MAT0A  = 23999UL;
    TIMER0->MOCTL  = 2UL;
    TIMER0->INT_EN = 0x10UL;            /* MAT0A interrupt enable */
    TIMER0->IF_OF  = 0x10UL;            /* Clear pending flag */
    TIMER0->CTL    = (1UL << 7);        /* Reset counter */
    TIMER0->CTL    = (1UL << 0);        /* Enable counter first */
    TIMER0->CTL   |= (1UL << 15);       /* Continuous reload */
    INT0_0_ENABLE |= INT0_TIMER0_BIT;
}

void timer0_irq(void) {
    if (TIMER0->IF_OF & 0x10UL) {
        g_ticks_ms++;
        TIMER0->IF_OF = 0x10UL;
        TIMER0->CTL   = (1UL << 0);
        TIMER0->CTL  |= (1UL << 15);
    }
}

uint32_t timer_read_ms(void) {
    return g_ticks_ms;
}

uint32_t timer_read_us(void) {
    uint32_t ms1, ms2, cnt;
    do {
        ms1 = g_ticks_ms;
        cnt = TIMER0->COUNT & 0xFFFFUL;
        ms2 = g_ticks_ms;
    } while (ms1 != ms2);
    return ms1 * 1000UL + (cnt / 24UL);
}

void delay_us(uint32_t us) {
    uint32_t start = timer_read_us();
    while ((uint32_t)(timer_read_us() - start) < us) { }
}

void delay_ms(uint32_t ms) {
    while (ms--) {
        delay_us(1000);
        wdt_kick();
    }
}
