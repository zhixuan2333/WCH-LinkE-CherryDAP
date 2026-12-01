#include "rv_phy.h"
#include "ch32v30x.h"
#include "debug.h"

/* PA13 = SWDIO, PA14 = SWCLK (CFGHR nibbles 5 and 6), PC8 = nRESET */
#define DIO_PIN  13
#define CLK_PIN  14
#define DIO_MASK (1u << DIO_PIN)
#define CLK_MASK (1u << CLK_PIN)
#define RST_MASK (1u << 8)

#define CFG_SHIFT(pin) (((pin) - 8) * 4)
#define CFG_OUT_PP     0x3u /* output push-pull, 50 MHz */
#define CFG_IN_FLOAT   0x4u
#define CFG_IN_PULL    0x8u /* pull-up when ODR bit = 1 */

#define DIO_HIGH()  (GPIOA->BSHR = DIO_MASK)
#define DIO_LOW()   (GPIOA->BCR = DIO_MASK)
#define CLK_HIGH()  (GPIOA->BSHR = CLK_MASK)
#define CLK_LOW()   (GPIOA->BCR = CLK_MASK)
#define DIO_READ()  ((GPIOA->INDR & DIO_MASK) != 0)

/* TIM2 free-running at the timer clock (144 MHz: PCLK1 72 MHz x2) */
#define TICKS_PER_US 144u
#define NS_TO_TICKS(ns) ((uint16_t)(((ns) * TICKS_PER_US + 999u) / 1000u))

static rv_phy_mode_t phy_mode;
static uint16_t swd_half;  /* RVSWD half clock period, ticks */
static uint16_t sdi_t1;    /* SDI base pulse width, ticks */
static uint8_t dio_is_out; /* cached pin direction */

static inline uint16_t now(void)
{
    return (uint16_t)TIM2->CNT;
}

static inline void delay_ticks(uint16_t n)
{
    uint16_t t0 = now();
    while ((uint16_t)(now() - t0) < n) {
    }
}

static inline void pin_cfg(uint32_t pin, uint32_t cfg)
{
    uint32_t sh = CFG_SHIFT(pin);
    GPIOA->CFGHR = (GPIOA->CFGHR & ~(0xFu << sh)) | (cfg << sh);
}

static inline void dio_out(void)
{
    if (!dio_is_out) {
        pin_cfg(DIO_PIN, CFG_OUT_PP);
        dio_is_out = 1;
    }
}

static inline void dio_in(void)
{
    if (dio_is_out) {
        pin_cfg(DIO_PIN, CFG_IN_PULL);
        DIO_HIGH(); /* select pull-up */
        dio_is_out = 0;
    }
}

void rv_phy_init(void)
{
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOC, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);

    TIM2->CTLR1 = 0;
    TIM2->PSC = 0;
    TIM2->ATRLR = 0xFFFF;
    TIM2->SWEVGR = TIM_UG;
    TIM2->CTLR1 = TIM_CEN;

    /* nRESET released (open drain, high) */
    GPIOC->BSHR = RST_MASK;
    GPIOC->CFGHR = (GPIOC->CFGHR & ~(0xFu << 0)) | (0x7u << 0); /* PC8 OD 50 MHz */

    rv_phy_set_speed(RV_SPEED_HIGH);
    rv_phy_release();
}

void rv_phy_release(void)
{
    pin_cfg(DIO_PIN, CFG_IN_FLOAT);
    pin_cfg(CLK_PIN, CFG_IN_FLOAT);
    dio_is_out = 0;
    phy_mode = RV_PHY_NONE;
}

void rv_phy_set_mode(rv_phy_mode_t mode)
{
    phy_mode = mode;
    DIO_HIGH();
    CLK_HIGH();
    pin_cfg(DIO_PIN, CFG_OUT_PP);
    dio_is_out = 1;
    if (mode == RV_PHY_RVSWD) {
        pin_cfg(CLK_PIN, CFG_OUT_PP);
    } else {
        pin_cfg(CLK_PIN, CFG_IN_FLOAT);
    }
    Delay_Us(10);
}

rv_phy_mode_t rv_phy_get_mode(void)
{
    return phy_mode;
}

void rv_phy_set_speed(rv_speed_t speed)
{
    switch (speed) {
        case RV_SPEED_HIGH: /* ~6 MHz RVSWD */
            swd_half = NS_TO_TICKS(83);
            sdi_t1 = NS_TO_TICKS(250);
            break;
        case RV_SPEED_MEDIUM: /* ~4 MHz RVSWD */
            swd_half = NS_TO_TICKS(125);
            sdi_t1 = NS_TO_TICKS(350);
            break;
        default: /* ~400 kHz RVSWD */
            swd_half = NS_TO_TICKS(1250);
            sdi_t1 = NS_TO_TICKS(500);
            break;
    }
}

void rv_phy_reset_pin(int asserted)
{
    if (asserted) {
        GPIOC->BCR = RST_MASK;
    } else {
        GPIOC->BSHR = RST_MASK;
    }
}

/* ------------------------------------------------------------------------ */
/* RVSWD (2-wire)                                                           */
/* ------------------------------------------------------------------------ */

static void swd_send_bit(int v)
{
    CLK_LOW();
    if (v) {
        DIO_HIGH();
    } else {
        DIO_LOW();
    }
    dio_out();
    delay_ticks(swd_half);
    CLK_HIGH();
    delay_ticks(swd_half);
}

static int swd_read_bit(void)
{
    dio_in();
    CLK_LOW();
    delay_ticks(swd_half);
    int r = DIO_READ();
    CLK_HIGH();
    delay_ticks(swd_half);
    return r;
}

static void swd_start(void)
{
    CLK_HIGH();
    DIO_HIGH();
    dio_out();
    delay_ticks(swd_half);
    DIO_LOW(); /* start: DIO falls while CLK is high */
    delay_ticks(swd_half);
}

static void swd_stop(void)
{
    CLK_LOW();
    delay_ticks(swd_half);
    DIO_LOW();
    dio_out();
    delay_ticks(swd_half);
    CLK_HIGH();
    delay_ticks(swd_half);
    DIO_HIGH(); /* stop: DIO rises while CLK is high */
}

static void swd_finish(void)
{
    swd_read_bit();
    swd_read_bit();
    swd_read_bit();
    swd_send_bit(1);
    swd_send_bit(0);
    swd_stop();
}

static void swd_header(uint8_t addr, int write)
{
    int parity = write;

    swd_start();
    for (int i = 6; i >= 0; i--) {
        int v = (addr >> i) & 1;
        parity ^= v;
        swd_send_bit(v);
    }
    swd_send_bit(write);
    swd_send_bit(parity);
    swd_read_bit();
    swd_read_bit();
    swd_read_bit();
    swd_send_bit(0);
    swd_send_bit(0);
}

static void rvswd_write(uint8_t addr, uint32_t value)
{
    int parity = 0;

    swd_header(addr, 1);
    for (int i = 31; i >= 0; i--) {
        int v = (value >> i) & 1;
        parity ^= v;
        swd_send_bit(v);
    }
    swd_send_bit(parity);
    swd_finish();
}

static int rvswd_read(uint8_t addr, uint32_t *value)
{
    uint32_t v = 0;
    int parity = 0;

    swd_header(addr, 0);
    for (int i = 0; i < 32; i++) {
        int b = swd_read_bit();
        v = (v << 1) | (uint32_t)b;
        parity ^= b;
    }
    int p = swd_read_bit();
    swd_finish();
    if (p != parity) {
        return -1;
    }
    *value = v;
    return 0;
}

/* ------------------------------------------------------------------------ */
/* SDI (1-wire)                                                             */
/* ------------------------------------------------------------------------ */

static void sdi_send_bit(int v)
{
    DIO_LOW();
    delay_ticks(v ? sdi_t1 : (uint16_t)(sdi_t1 * 4));
    DIO_HIGH();
    delay_ticks(sdi_t1);
}

/* 0/1, or -1 if the line never came back high */
static int sdi_read_bit(void)
{
    DIO_LOW();
    delay_ticks(sdi_t1);
    dio_in();
    delay_ticks((uint16_t)(sdi_t1 * 2));
    int r = DIO_READ();

    uint16_t t0 = now();
    while (!DIO_READ()) {
        if ((uint16_t)(now() - t0) > (uint16_t)(sdi_t1 * 16)) {
            DIO_HIGH();
            dio_out();
            return -1;
        }
    }
    DIO_HIGH();
    dio_out();
    delay_ticks(sdi_t1 / 2);
    return r;
}

static void sdi_header(uint8_t addr, int write)
{
    DIO_HIGH();
    dio_out();
    sdi_send_bit(1); /* start */
    for (int i = 6; i >= 0; i--) {
        sdi_send_bit((addr >> i) & 1);
    }
    sdi_send_bit(write);
}

static void sdi_write(uint8_t addr, uint32_t value)
{
    sdi_header(addr, 1);
    for (int i = 31; i >= 0; i--) {
        sdi_send_bit((value >> i) & 1);
    }
}

static int sdi_read(uint8_t addr, uint32_t *value)
{
    uint32_t v = 0;

    sdi_header(addr, 0);
    for (int i = 0; i < 32; i++) {
        int b = sdi_read_bit();
        if (b < 0) {
            return -2;
        }
        v = (v << 1) | (uint32_t)b;
    }
    *value = v;
    return 0;
}

/* ------------------------------------------------------------------------ */

void rv_phy_write(uint8_t addr, uint32_t value)
{
    __disable_irq();
    if (phy_mode == RV_PHY_RVSWD) {
        rvswd_write(addr, value);
    } else if (phy_mode == RV_PHY_SDI) {
        sdi_write(addr, value);
    }
    __enable_irq();
    /* bus idle between frames ("sometimes 2us is too short", ch32fun) */
    Delay_Us(phy_mode == RV_PHY_SDI ? 8 : 2);
}

int rv_phy_read(uint8_t addr, uint32_t *value)
{
    int r = -3;

    __disable_irq();
    if (phy_mode == RV_PHY_RVSWD) {
        r = rvswd_read(addr, value);
    } else if (phy_mode == RV_PHY_SDI) {
        r = sdi_read(addr, value);
    }
    __enable_irq();
    Delay_Us(phy_mode == RV_PHY_SDI ? 8 : 2);
    if (r != 0 && phy_mode == RV_PHY_SDI) {
        Delay_Us(100); /* aborted mid-frame: long idle so the target resyncs */
    }
    return r;
}
