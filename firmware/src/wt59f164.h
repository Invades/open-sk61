#ifndef WT59F164_H
#define WT59F164_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define REG32(addr) (*(volatile uint32_t *)(uintptr_t)(addr))

/* ============================================================================
 * Reboot Mailbox (SRAM 0x00101FFC - preserved across WDT reset, read by CDBoot)
 * ============================================================================ */
#define BOOT_MAILBOX_ADDR   0x00101FFCUL
#define BOOT_MAILBOX        REG32(BOOT_MAILBOX_ADDR)
#define BOOT_MAGIC_CDBOOT   0x424D4941UL /* "BMIA" -> enter CDBoot 1EA7:0905 */
#define BOOT_MAGIC_ISP      0x424D4953UL /* "BMIS" -> enter Mask ROM ISP 040B:6821 */
#define BOOT_MAGIC_APP      0x424D4150UL /* "BMAP" -> skip scan, boot app */

/* ============================================================================
 * System Control (0x0020_0000)
 * ============================================================================ */
#define SYS_BASE            0x00200000UL
#define SYS_OPTION1         REG32(SYS_BASE + 0x00)
#define SYS_CLOCK_SELECT    REG32(SYS_BASE + 0x04)
#define SYS_RST             REG32(SYS_BASE + 0x0C)
#define SYS_CLOCK_DIS1      REG32(SYS_BASE + 0x10)
#define SYS_CLOCK_DIS2      REG32(SYS_BASE + 0x14)
#define SYS_USBPLL_CTRL     REG32(SYS_BASE + 0x34)
#define SYS_AUXPLL_CTRL     REG32(SYS_BASE + 0x38)
#define SYS_HSE_CLK_MUX     REG32(SYS_BASE + 0x3C)

/* SYS_CLOCK_SELECT bits */
#define SYS_CLK_SW_HSE      (1UL << 0)
#define SYS_CLK_JTAG_EN     (1UL << 2) /* Keep = 1 on SK61 so TCKC/TMSC remain JTAG! */

/* ============================================================================
 * Watchdog Timer (0x0020_0800)
 * ============================================================================ */
#define WDT_BASE            0x00200800UL
#define WDT_CTL             REG32(WDT_BASE + 0x00)
#define WDT_RST             REG32(WDT_BASE + 0x04)
#define WDT_DET             REG32(WDT_BASE + 0x08)

#define WDT_CTL_DISABLE     0x80UL
#define WDT_CTL_RC128K      0x40UL /* Independent 128 kHz internal RC clock */

/* ============================================================================
 * Interrupt Controller (0x0020_0D00 -> CPU HW0)
 * ============================================================================ */
#define INT_BASE            0x00200D00UL
#define INT0_0_ENABLE       REG32(INT_BASE + 0x00)
#define INT0_1_ENABLE       REG32(INT_BASE + 0x04)
#define INT0_0_FLAG         REG32(INT_BASE + 0x10)
#define INT0_1_FLAG         REG32(INT_BASE + 0x14)

#define INT0_TIMER0_BIT     (1UL << 3)
#define INT0_TIMER1_BIT     (1UL << 4)
#define INT0_TIMER2_BIT     (1UL << 5)
#define INT0_TIMER3_BIT     (1UL << 6)
#define INT0_UART0_BIT      (1UL << 7)

/* ============================================================================
 * GPIO A - D (0x001F_6800)
 * ============================================================================ */
typedef struct {
    volatile uint32_t ACT;      /* +0x00: 1=GPIO, 0=Special function */
    volatile uint32_t OEN;      /* +0x04: 1=Input, 0=Output */
    volatile uint32_t OMOD;     /* +0x08: 1=Open-drain, 0=Push-pull */
    volatile uint32_t IN_DATA;  /* +0x0C: Read pin level */
    volatile uint32_t OUT_DATA; /* +0x10: Write output data */
    volatile uint32_t REN;      /* +0x14: 1=Pull disabled, 0=Pull enabled */
    volatile uint32_t RS;       /* +0x18: 1=Pull-up, 0=Pull-down */
    volatile uint32_t BR;       /* +0x1C: Write 1 -> drive LOW */
    volatile uint32_t BS;       /* +0x20: Write 1 -> drive HIGH */
    volatile uint32_t ANA;      /* +0x24: 1=Disable digital input buffer, 0=Enable */
} gpio_port_t;

#define GPIOA_BASE          0x001F6800UL
#define GPIOB_BASE          0x001F6880UL
#define GPIOC_BASE          0x001F6900UL
#define GPIOD_BASE          0x001F6980UL

#define GPIOA               ((gpio_port_t *)GPIOA_BASE)
#define GPIOB               ((gpio_port_t *)GPIOB_BASE)
#define GPIOC               ((gpio_port_t *)GPIOC_BASE)
#define GPIOD               ((gpio_port_t *)GPIOD_BASE)

typedef struct {
    gpio_port_t *port;
    uint32_t mask;
} gpio_pin_t;

static inline void gpio_config_output_pp(gpio_port_t *p, uint32_t mask, bool high) {
    p->ACT |= mask;
    p->REN |= mask;
    p->OMOD &= ~mask;
    p->OEN &= ~mask;
    if (high) p->BS = mask;
    else      p->BR = mask;
}

static inline void gpio_config_output_od(gpio_port_t *p, uint32_t mask, bool high) {
    p->ACT |= mask;
    p->REN |= mask;
    p->OMOD |= mask;
    p->OEN &= ~mask;
    if (high) p->BS = mask;
    else      p->BR = mask;
}

static inline void gpio_config_input_floating(gpio_port_t *p, uint32_t mask) {
    p->ACT |= mask;
    p->REN |= mask;
    p->OEN |= mask;
    p->ANA &= ~mask;
}

static inline void gpio_config_input_pullup(gpio_port_t *p, uint32_t mask) {
    p->ACT |= mask;
    p->REN &= ~mask;
    p->RS  |= mask;
    p->OEN |= mask;
    p->ANA &= ~mask;
}

/* ============================================================================
 * Timers 0 - 3 (0x0020_1C00 + n*0x400)
 * ============================================================================ */
typedef struct {
    volatile uint32_t CTL;      /* +0x00 */
    volatile uint32_t COUNT;    /* +0x04 */
    volatile uint32_t PSCL;     /* +0x08 */
    volatile uint32_t PCNT;     /* +0x0C */
    volatile uint32_t CCTL;     /* +0x10 */
    volatile uint32_t CICTL;    /* +0x14 */
    volatile uint32_t MCTL;     /* +0x18 */
    volatile uint32_t MOCTL;    /* +0x1C */
    volatile uint32_t _res[4];  /* +0x20..+0x2C */
    volatile uint32_t MAT0A;    /* +0x30 */
    volatile uint32_t MAT0B;    /* +0x34 */
    volatile uint32_t MAT1A;    /* +0x38 */
    volatile uint32_t MAT1B;    /* +0x3C */
    volatile uint32_t IF_OF;    /* +0x40 */
    volatile uint32_t INT_EN;   /* +0x44 */
    volatile uint32_t DMA_FLAG; /* +0x48 */
    volatile uint32_t DMA_EN;   /* +0x4C */
} timer_t;

#define TIMER0              ((timer_t *)0x00201C00UL)
#define TIMER1              ((timer_t *)0x00202000UL)
#define TIMER2              ((timer_t *)0x00202400UL)
#define TIMER3              ((timer_t *)0x00202800UL)

/* ============================================================================
 * SPI1 (0x0020_4800) - External SPI NOR Flash U3
 * ============================================================================ */
typedef struct {
    volatile uint32_t CR1;      /* +0x00 */
    volatile uint32_t CR2;      /* +0x04 */
    volatile uint32_t IER;      /* +0x08 */
    volatile uint32_t ISR;      /* +0x0C */
    volatile uint32_t TDR;      /* +0x10 */
    volatile uint32_t RDR;      /* +0x14 */
} spi_t;

#define SPI1                ((spi_t *)0x00204800UL)

/* ============================================================================
 * USB Device Controller (0x0020_7800)
 * ============================================================================ */
#define USB_BASE            0x00207800UL
#define USB_FADDR           REG32(USB_BASE + 0x00)
#define USB_USBFI           REG32(USB_BASE + 0x04)
#define USB_USBFIE          REG32(USB_BASE + 0x08)
#define USB_SIEI            REG32(USB_BASE + 0x0C)
#define USB_EPINDEX         REG32(USB_BASE + 0x14)
#define USB_EPCON           REG32(USB_BASE + 0x18)
#define USB_TXDAT           REG32(USB_BASE + 0x20)
#define USB_TXCON           REG32(USB_BASE + 0x24)
#define USB_TXFLG           REG32(USB_BASE + 0x28)
#define USB_TXCNT           REG32(USB_BASE + 0x2C)
#define USB_TXSTAT          REG32(USB_BASE + 0x30)
#define USB_USBFI_CLR       REG32(USB_BASE + 0x40)
#define USB_USBFI2          REG32(USB_BASE + 0x44)
#define USB_USBFIE2         REG32(USB_BASE + 0x48)
#define USB_REP             REG32(USB_BASE + 0x4C)
#define USB_TXEN            REG32(USB_BASE + 0x50)
#define USB_RXDAT           REG32(USB_BASE + 0x60)
#define USB_RXCON           REG32(USB_BASE + 0x64)
#define USB_RXFLG           REG32(USB_BASE + 0x68)
#define USB_RXCNT           REG32(USB_BASE + 0x6C)
#define USB_RXSTAT          REG32(USB_BASE + 0x70)
#define USB_FRAME           REG32(USB_BASE + 0xC0)

/* ============================================================================
 * NDS32 CPU System Register Helpers
 * ============================================================================ */
static inline void irq_disable(void) {
    __asm__ volatile("setgie.d\n\tdsb" ::: "memory");
}

static inline void irq_enable(void) {
    __asm__ volatile("setgie.e\n\tdsb" ::: "memory");
}

static inline void nds32_set_int_mask(uint32_t mask) {
    __asm__ volatile("mtsr %0, $int_mask\n\tdsb" :: "r"(mask) : "memory");
}

/* Core firmware interfaces */
void *memset(void *dst, int c, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
void sys_clock_init(void);
void wdt_arm_safe(void);
void wdt_kick(void);
void reboot_to_cdboot(void) __attribute__((noreturn));
void reboot_to_isp(void) __attribute__((noreturn));

void timer0_init(void);
void timer0_irq(void);
uint32_t timer_read_ms(void);
uint32_t timer_read_us(void);
void delay_us(uint32_t us);
void delay_ms(uint32_t ms);

#endif /* WT59F164_H */
