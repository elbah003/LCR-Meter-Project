/*
 * main.c  -  EE 3951W Junior Design: LCR meter firmware
 * MCU:     PIC24FJ64GA002 (U1), 8 MHz crystal + 4x PLL, Fcy = 16 MHz
 * Display: Waveshare 1.28" round LCD, GC9A01, 240x240, 4-wire SPI (J4)
 * Touch:   CST816S, I2C address 0x15 (J5)
 *
 * Signal chain (from the schematic)
 *   PWM_OUT (RP6, pin 15) -> 4th-order Butterworth, fc = 9.8 kHz (U2A/U2B)
 *     -> V_A: 1 kHz, 1.0 V peak on 1.65 V
 *   V_A -> R11 = R_S (1 k, 1%) -> DUT (J3) -> V_BIAS (U4A, 1.65 V)
 *   U3A buffers V_A, U3B buffers the DUT node (V_DUT)
 *   U4B: V_I = 1.5 * (V_A - V_DUT) + V_BIAS   (current sense)
 *   ADC: V_DUT -> AN9 (pin 26), V_I -> AN10 (pin 25), V_BIAS -> AN11 (pin 24)
 *
 * Measurement
 *   OC1 makes a 64 kHz PWM (Timer2). Its duty steps through a 64-point sine
 *   table once per ADC interrupt, so V_A is exactly 1 kHz.
 *   Timer3 triggers the ADC at 128 kHz, alternating AN9 and AN10, with one
 *   interrupt per pair (64 kHz). Each sample is multiplied by sine and cosine
 *   over exactly 64 whole cycles (64 ms), which rejects DC and harmonics.
 *   The DUT current is V_I / (1.5 * R_S), so
 *       Z = 1.5 * R_S * (V_DUT phasor / V_I phasor)
 *   This ratio does not depend on the exact V_A amplitude or the ADC scale.
 *
 * Using it
 *   Tap the screen         : switch series / parallel model
 *   Hold 2 s, leads shorted: short calibration
 *   Hold 2 s, leads open   : open calibration
 *   Calibration is saved in flash (SAVE_CAL_TO_FLASH) and survives power-off.
 *   Reprogramming the chip clears it.
 *
 * Project: XC16, device PIC24FJ64GA002. This must be the only .c file in the
 * project. Recommended: Project Properties > xc16-gcc > Optimizations >
 * Optimization level 1 (free in XC16).
 *
 * Pin map
 *   pin  2  RA0          LCD_RST           pin 16  RB7 / RP7    LCD_SCLK (SCK1)
 *   pin  3  RA1          unused, low       pin 17  RB8          TP_SCL (SCL1)
 *   pin  6  RB2          unused, low       pin 18  RB9          TP_SDA (SDA1)
 *   pin  7  RB3          unused, low       pin 21  RB10 / RP10  LCD_MOSI (SDO1)
 *   pin 11  RB4          TP_INT (input)    pin 22  RB11 / RP11  LCD_BL (OC2 PWM)
 *   pin 12  RA4          TP_RST            pin 23  RB12         LCD_CS
 *   pin 14  RB5          LCD_DC            pin 24  RB13 / AN11  V_BIAS
 *   pin 15  RB6 / RP6    PWM_OUT (OC1)     pin 25  RB14 / AN10  V_I
 *                                          pin 26  RB15 / AN9   V_DUT
 */

#define FCY 16000000UL
#include <xc.h>
#include <libpic30.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

/* ------------------------------------------------------------------------
 * Configuration bits (same as the test program that worked)
 * ---------------------------------------------------------------------- */
#pragma config POSCMOD = HS        /* HS crystal                         */
#pragma config I2C1SEL = PRI       /* I2C1 on RB8/RB9                    */
#pragma config IOL1WAY = OFF
#pragma config OSCIOFNC = OFF
#pragma config FCKSM = CSDCMD
#pragma config FNOSC = PRIPLL      /* primary oscillator with PLL        */
#pragma config IESO = OFF
#pragma config WDTPS = PS32768
#pragma config FWPSA = PR128
#pragma config WINDIS = OFF
#pragma config FWDTEN = OFF
#pragma config ICS = PGx1
#pragma config GWRP = OFF
#pragma config GCP = OFF
#pragma config JTAGEN = OFF

/* ------------------------------------------------------------------------
 * Display / touch settings.
 * IMPORTANT: if you changed any of these to get the test working, copy the
 * same values here.
 * ---------------------------------------------------------------------- */
#define SPI_SPRE      4      /* 4 -> 4 MHz SCK, 6 -> 8 MHz (faster redraws)   */
#define I2C_100KHZ    1      /* 1 -> 100 kHz, 0 -> 400 kHz                    */
#define MADCTL_VAL    0x08
#define LCD_INVERT    1
#define TOUCH_SWAP_XY 0
#define TOUCH_FLIP_X  0
#define TOUCH_FLIP_Y  0

/* ------------------------------------------------------------------------
 * Meter settings
 * ---------------------------------------------------------------------- */
#define RS_OHMS          1000.0f  /* measure R11 with a DMM and enter it      */
#define DIFF_GAIN        1.5f     /* U4B gain: R14/R12 = R15/R13 = 15k/10k    */
#define PHASE_LAG_I_DEG  0.0f     /* extra phase lag of the V_I path. The
                                     extra op-amp stage (MCP6002, 1 MHz GBW)
                                     adds roughly 0.1 deg. Trim with a good
                                     film capacitor until D reads ~0.000      */
#define SINE_AMPL        76       /* PWM counts (of 125). Unity-gain filter:
                                     76/125 * 1.65 V = 1.0 V peak at V_A      */
#define BACKLIGHT_PCT    80
#define SAVE_CAL_TO_FLASH 1       /* 0 = keep calibration in RAM only         */

/* ------------------------------------------------------------------------
 * Pins
 * ---------------------------------------------------------------------- */
#define LCD_RST_LAT  LATAbits.LATA0
#define TP_RST_LAT   LATAbits.LATA4
#define LCD_DC_LAT   LATBbits.LATB5
#define LCD_BL_LAT   LATBbits.LATB11
#define LCD_CS_LAT   LATBbits.LATB12

#define LCD_W 240
#define LCD_H 240

/* RGB565 colours */
#define C_BLACK   0x0000
#define C_WHITE   0xFFFF
#define C_RED     0xF800
#define C_GREEN   0x07E0
#define C_BLUE    0x001F
#define C_YELLOW  0xFFE0
#define C_CYAN    0x07FF
#define C_MAGENTA 0xF81F
#define C_ORANGE  0xFD20
#define C_GREY    0x8410
#define C_DKGREY  0x2104

/* Special characters in the font */
#define CH_OHM   "\x80"
#define CH_MU    0x81
#define CH_DEG   "\x82"

/* ========================================================================
 * Millisecond tick (Timer1, 1 kHz)
 * ====================================================================== */
static volatile uint32_t ms_ticks;

void __attribute__((interrupt, no_auto_psv)) _T1Interrupt(void)
{
    ms_ticks++;
    IFS0bits.T1IF = 0;
}

static uint32_t millis(void)
{
    uint32_t a, b;
    do { a = ms_ticks; b = ms_ticks; } while (a != b);
    return a;
}

static void timer1_init(void)
{
    T1CON = 0;                 /* Fcy, 1:1 */
    TMR1 = 0;
    PR1 = (uint16_t)(FCY / 1000UL - 1UL);
    IPC0bits.T1IP = 3;
    IFS0bits.T1IF = 0;
    IEC0bits.T1IE = 1;
    T1CONbits.TON = 1;
}

/* ========================================================================
 * Clock, pins, PPS
 * ====================================================================== */
static void clock_init(void)
{
    uint16_t t = 60000;
    CLKDIV = 0;                               /* DOZE 1:1 */
    while (!OSCCONbits.LOCK && --t) { }       /* wait for PLL lock */
}

static void pins_init(void)
{
    /* AN9, AN10, AN11 analog; everything else digital */
    AD1PCFG = 0xFFFF & ~((1u << 9) | (1u << 10) | (1u << 11));

    LATA = 0;
    LATB = 0;
    LCD_CS_LAT  = 1;
    LCD_RST_LAT = 1;
    LCD_DC_LAT  = 1;
    TP_RST_LAT  = 1;

    TRISAbits.TRISA0  = 0;     /* LCD_RST          */
    TRISAbits.TRISA1  = 0;     /* unused, low      */
    TRISAbits.TRISA4  = 0;     /* TP_RST           */
    TRISBbits.TRISB2  = 0;     /* unused, low      */
    TRISBbits.TRISB3  = 0;     /* unused, low      */
    TRISBbits.TRISB4  = 1;     /* TP_INT           */
    TRISBbits.TRISB5  = 0;     /* LCD_DC           */
    TRISBbits.TRISB6  = 0;     /* PWM_OUT (OC1)    */
    TRISBbits.TRISB7  = 0;     /* LCD_SCLK         */
    TRISBbits.TRISB10 = 0;     /* LCD_MOSI         */
    TRISBbits.TRISB11 = 0;     /* LCD_BL (OC2)     */
    TRISBbits.TRISB12 = 0;     /* LCD_CS           */
    TRISBbits.TRISB13 = 1;     /* AN11 V_BIAS      */
    TRISBbits.TRISB14 = 1;     /* AN10 V_I         */
    TRISBbits.TRISB15 = 1;     /* AN9  V_DUT       */

    __builtin_write_OSCCONL(OSCCON & 0xBF);   /* unlock PPS */
    RPOR3bits.RP6R  = 18;                     /* RP6  = OC1     */
    RPOR3bits.RP7R  = 8;                      /* RP7  = SCK1OUT */
    RPOR5bits.RP10R = 7;                      /* RP10 = SDO1    */
    RPOR5bits.RP11R = 19;                     /* RP11 = OC2     */
    __builtin_write_OSCCONL(OSCCON | 0x40);   /* lock PPS */
}

/* ========================================================================
 * SPI1 + GC9A01
 * ====================================================================== */
static void spi_init(void)
{
    SPI1STAT = 0;
    /* CKE=1 (bit 8), MSTEN=1 (bit 5), SPRE (bits 4:2), PPRE=1:1 (bits 1:0) */
    SPI1CON1 = 0x0100 | 0x0020 | ((SPI_SPRE & 7) << 2) | 0x0003;
    SPI1CON2 = 0;
    SPI1STATbits.SPIEN = 1;
}

static inline void spi_tx(uint8_t b)
{
    uint8_t dummy;
    SPI1BUF = b;
    while (!SPI1STATbits.SPIRBF) { }
    dummy = (uint8_t)SPI1BUF;
    (void)dummy;
}

static void lcd_cmd(uint8_t c)
{
    LCD_DC_LAT = 0;
    LCD_CS_LAT = 0;
    spi_tx(c);
    LCD_CS_LAT = 1;
}

static void lcd_data(const uint8_t *d, uint8_t n)
{
    LCD_DC_LAT = 1;
    LCD_CS_LAT = 0;
    while (n--) spi_tx(*d++);
    LCD_CS_LAT = 1;
}

/* GC9A01 init (manufacturer sequence used by Waveshare's demos).
 * Format: command, number of data bytes, data...   0x00 ends the table. */
static const uint8_t gc9a01_init_tbl[] = {
    0xEF, 0,
    0xEB, 1, 0x14,
    0xFE, 0,
    0xEF, 0,
    0xEB, 1, 0x14,
    0x84, 1, 0x40,
    0x85, 1, 0xFF,
    0x86, 1, 0xFF,
    0x87, 1, 0xFF,
    0x88, 1, 0x0A,
    0x89, 1, 0x21,
    0x8A, 1, 0x00,
    0x8B, 1, 0x80,
    0x8C, 1, 0x01,
    0x8D, 1, 0x01,
    0x8E, 1, 0xFF,
    0x8F, 1, 0xFF,
    0xB6, 2, 0x00, 0x20,
    0x36, 1, MADCTL_VAL,
    0x3A, 1, 0x05,                         /* 16-bit RGB565 */
    0x90, 4, 0x08, 0x08, 0x08, 0x08,
    0xBD, 1, 0x06,
    0xBC, 1, 0x00,
    0xFF, 3, 0x60, 0x01, 0x04,
    0xC3, 1, 0x13,
    0xC4, 1, 0x13,
    0xC9, 1, 0x22,
    0xBE, 1, 0x11,
    0xE1, 2, 0x10, 0x0E,
    0xDF, 3, 0x21, 0x0C, 0x02,
    0xF0, 6, 0x45, 0x09, 0x08, 0x08, 0x26, 0x2A,
    0xF1, 6, 0x43, 0x70, 0x72, 0x36, 0x37, 0x6F,
    0xF2, 6, 0x45, 0x09, 0x08, 0x08, 0x26, 0x2A,
    0xF3, 6, 0x43, 0x70, 0x72, 0x36, 0x37, 0x6F,
    0xED, 2, 0x1B, 0x0B,
    0xAE, 1, 0x77,
    0xCD, 1, 0x63,
    0x70, 9, 0x07, 0x07, 0x04, 0x0E, 0x0F, 0x09, 0x07, 0x08, 0x03,
    0xE8, 1, 0x34,
    0x62, 12, 0x18, 0x0D, 0x71, 0xED, 0x70, 0x70, 0x18, 0x0F, 0x71, 0xEF, 0x70, 0x70,
    0x63, 12, 0x18, 0x11, 0x71, 0xF1, 0x70, 0x70, 0x18, 0x13, 0x71, 0xF3, 0x70, 0x70,
    0x64, 7, 0x28, 0x29, 0xF1, 0x01, 0xF1, 0x00, 0x07,
    0x66, 10, 0x3C, 0x00, 0xCD, 0x67, 0x45, 0x45, 0x10, 0x00, 0x00, 0x00,
    0x67, 10, 0x00, 0x3C, 0x00, 0x00, 0x00, 0x01, 0x54, 0x10, 0x32, 0x98,
    0x74, 7, 0x10, 0x85, 0x80, 0x00, 0x00, 0x4E, 0x00,
    0x98, 2, 0x3E, 0x07,
    0x35, 0,                                /* tearing effect line on */
    0x00
};

static void lcd_init(void)
{
    const uint8_t *p = gc9a01_init_tbl;
    uint8_t buf[12];

    LCD_CS_LAT = 1;
    LCD_RST_LAT = 1;  __delay_ms(10);
    LCD_RST_LAT = 0;  __delay_ms(10);
    LCD_RST_LAT = 1;  __delay_ms(120);

    while (*p) {
        uint8_t cmd = *p++;
        uint8_t n = *p++;
        uint8_t i;
        for (i = 0; i < n; i++) buf[i] = *p++;
        lcd_cmd(cmd);
        if (n) lcd_data(buf, n);
    }

    lcd_cmd(LCD_INVERT ? 0x21 : 0x20);
    lcd_cmd(0x11);                       /* sleep out */
    __delay_ms(120);
    lcd_cmd(0x29);                       /* display on */
    __delay_ms(20);
}

/* Set the drawing window and leave CS low, ready for pixel data */
static void lcd_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    uint8_t d[4];
    lcd_cmd(0x2A);
    d[0] = x0 >> 8; d[1] = x0; d[2] = x1 >> 8; d[3] = x1;
    lcd_data(d, 4);
    lcd_cmd(0x2B);
    d[0] = y0 >> 8; d[1] = y0; d[2] = y1 >> 8; d[3] = y1;
    lcd_data(d, 4);
    lcd_cmd(0x2C);
    LCD_DC_LAT = 1;
    LCD_CS_LAT = 0;
}

static inline void lcd_px(uint16_t c)
{
    spi_tx(c >> 8);
    spi_tx(c & 0xFF);
}

static inline void lcd_end(void)
{
    LCD_CS_LAT = 1;
}

static void lcd_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c)
{
    uint32_t n;
    uint8_t hi = c >> 8, lo = c & 0xFF;

    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > LCD_W) w = LCD_W - x;
    if (y + h > LCD_H) h = LCD_H - y;
    if (w <= 0 || h <= 0) return;

    lcd_window(x, y, x + w - 1, y + h - 1);
    n = (uint32_t)w * (uint32_t)h;
    while (n--) { spi_tx(hi); spi_tx(lo); }
    lcd_end();
}

static void lcd_fill(uint16_t c)
{
    lcd_fill_rect(0, 0, LCD_W, LCD_H, c);
}

static uint16_t isqrt16(uint16_t v)
{
    uint16_t r = 0, b = 0x4000;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
        b >>= 2;
    }
    return r;
}

static void lcd_fill_circle(int16_t cx, int16_t cy, int16_t r, uint16_t c)
{
    int16_t dy;
    for (dy = -r; dy <= r; dy++) {
        int16_t half = (int16_t)isqrt16((uint16_t)(r * r - dy * dy));
        lcd_fill_rect(cx - half, cy + dy, 2 * half + 1, 1, c);
    }
}

/* ------------------------------------------------------------------------
 * 5x7 font (columns, bit 0 = top row), ASCII 0x20..0x7E
 * ---------------------------------------------------------------------- */
static const uint8_t font5x7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x5F,0x00,0x00}, {0x00,0x07,0x00,0x07,0x00}, {0x14,0x7F,0x14,0x7F,0x14},
    {0x24,0x2A,0x7F,0x2A,0x12}, {0x23,0x13,0x08,0x64,0x62}, {0x36,0x49,0x56,0x20,0x50}, {0x00,0x05,0x03,0x00,0x00},
    {0x00,0x1C,0x22,0x41,0x00}, {0x00,0x41,0x22,0x1C,0x00}, {0x2A,0x1C,0x7F,0x1C,0x2A}, {0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08}, {0x00,0x60,0x60,0x00,0x00}, {0x20,0x10,0x08,0x04,0x02},
    {0x3E,0x51,0x49,0x45,0x3E}, {0x00,0x42,0x7F,0x40,0x00}, {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4B,0x31},
    {0x18,0x14,0x12,0x7F,0x10}, {0x27,0x45,0x45,0x45,0x39}, {0x3C,0x4A,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1E}, {0x00,0x36,0x36,0x00,0x00}, {0x00,0x56,0x36,0x00,0x00},
    {0x08,0x14,0x22,0x41,0x00}, {0x14,0x14,0x14,0x14,0x14}, {0x00,0x41,0x22,0x14,0x08}, {0x02,0x01,0x51,0x09,0x06},
    {0x32,0x49,0x79,0x41,0x3E}, {0x7E,0x11,0x11,0x11,0x7E}, {0x7F,0x49,0x49,0x49,0x36}, {0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C}, {0x7F,0x49,0x49,0x49,0x41}, {0x7F,0x09,0x09,0x09,0x01}, {0x3E,0x41,0x49,0x49,0x7A},
    {0x7F,0x08,0x08,0x08,0x7F}, {0x00,0x41,0x7F,0x41,0x00}, {0x20,0x40,0x41,0x3F,0x01}, {0x7F,0x08,0x14,0x22,0x41},
    {0x7F,0x40,0x40,0x40,0x40}, {0x7F,0x02,0x0C,0x02,0x7F}, {0x7F,0x04,0x08,0x10,0x7F}, {0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06}, {0x3E,0x41,0x51,0x21,0x5E}, {0x7F,0x09,0x19,0x29,0x46}, {0x46,0x49,0x49,0x49,0x31},
    {0x01,0x01,0x7F,0x01,0x01}, {0x3F,0x40,0x40,0x40,0x3F}, {0x1F,0x20,0x40,0x20,0x1F}, {0x3F,0x40,0x38,0x40,0x3F},
    {0x63,0x14,0x08,0x14,0x63}, {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43}, {0x00,0x7F,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20}, {0x00,0x41,0x41,0x7F,0x00}, {0x04,0x02,0x01,0x02,0x04}, {0x40,0x40,0x40,0x40,0x40},
    {0x00,0x01,0x02,0x04,0x00}, {0x20,0x54,0x54,0x54,0x78}, {0x7F,0x48,0x44,0x44,0x38}, {0x38,0x44,0x44,0x44,0x20},
    {0x38,0x44,0x44,0x48,0x7F}, {0x38,0x54,0x54,0x54,0x18}, {0x08,0x7E,0x09,0x01,0x02}, {0x0C,0x52,0x52,0x52,0x3E},
    {0x7F,0x08,0x04,0x04,0x78}, {0x00,0x44,0x7D,0x40,0x00}, {0x20,0x40,0x44,0x3D,0x00}, {0x7F,0x10,0x28,0x44,0x00},
    {0x00,0x41,0x7F,0x40,0x00}, {0x7C,0x04,0x18,0x04,0x78}, {0x7C,0x08,0x04,0x04,0x78}, {0x38,0x44,0x44,0x44,0x38},
    {0x7C,0x14,0x14,0x14,0x08}, {0x08,0x14,0x14,0x18,0x7C}, {0x7C,0x08,0x04,0x04,0x08}, {0x48,0x54,0x54,0x54,0x20},
    {0x04,0x3F,0x44,0x40,0x20}, {0x3C,0x40,0x40,0x20,0x7C}, {0x1C,0x20,0x40,0x20,0x1C}, {0x3C,0x40,0x30,0x40,0x3C},
    {0x44,0x28,0x10,0x28,0x44}, {0x0C,0x50,0x50,0x50,0x3C}, {0x44,0x64,0x54,0x4C,0x44}, {0x00,0x08,0x36,0x41,0x00},
    {0x00,0x00,0x7F,0x00,0x00}, {0x00,0x41,0x36,0x08,0x00}, {0x08,0x04,0x08,0x10,0x08}
};

/* 0x80 = Ohm, 0x81 = micro, 0x82 = degree */
static const uint8_t font_extra[3][5] = {
    {0x5C,0x62,0x02,0x62,0x5C},
    {0x7C,0x20,0x40,0x20,0x1C},
    {0x00,0x06,0x09,0x09,0x06}
};

static const uint8_t *glyph(uint8_t c)
{
    if (c >= 0x20 && c <= 0x7E) return font5x7[c - 0x20];
    if (c >= 0x80 && c <= 0x82) return font_extra[c - 0x80];
    return font5x7['?' - 0x20];
}

/* Draw one character cell (6x8 scaled by s), background included */
static void lcd_char(int16_t x, int16_t y, uint8_t ch, uint16_t fg, uint16_t bg, uint8_t s)
{
    const uint8_t *g = glyph(ch);
    uint8_t row, rs, col, cs;
    int16_t w = 6 * s, h = 8 * s;

    if (x < 0 || y < 0 || x + w > LCD_W || y + h > LCD_H) return;
    lcd_window(x, y, x + w - 1, y + h - 1);
    for (row = 0; row < 8; row++) {
        for (rs = 0; rs < s; rs++) {
            for (col = 0; col < 6; col++) {
                uint16_t c = (col < 5 && ((g[col] >> row) & 1)) ? fg : bg;
                for (cs = 0; cs < s; cs++) lcd_px(c);
            }
        }
    }
    lcd_end();
}

static void lcd_text(int16_t x, int16_t y, const char *str, uint16_t fg, uint16_t bg, uint8_t s)
{
    while (*str) {
        lcd_char(x, y, (uint8_t)*str++, fg, bg, s);
        x += 6 * s;
    }
}

/* Draw str centred in a fixed field of 'width' characters, padded with
 * spaces, so a shorter new string fully covers a longer old one. */
static void lcd_line(int16_t y, const char *str, uint8_t width, uint16_t fg, uint16_t bg, uint8_t s)
{
    char buf[24];
    uint8_t len = (uint8_t)strlen(str), lpad, i;
    if (width > sizeof(buf) - 1) width = sizeof(buf) - 1;
    if (len > width) len = width;
    lpad = (width - len) / 2;
    for (i = 0; i < width; i++) buf[i] = ' ';
    memcpy(&buf[lpad], str, len);
    buf[width] = 0;
    lcd_text((LCD_W - (int16_t)width * 6 * s) / 2, y, buf, fg, bg, s);
}

/* ========================================================================
 * I2C1 + CST816S
 * ====================================================================== */
#define TP_ADDR    0x15
#define I2C_TO     8000u

static void i2c_init(void)
{
    I2C1CON = 0;
#if I2C_100KHZ
    I2C1BRG = 157;             /* (Fcy/100k - Fcy/10M) - 1 */
    I2C1CON = 0x8200;          /* I2CEN, DISSLW (slew control off at 100 kHz) */
#else
    I2C1BRG = 37;              /* 400 kHz */
    I2C1CON = 0x8000;
#endif
}

static void i2c_reset(void)
{
    I2C1CONbits.I2CEN = 0;
    __delay_us(20);
    i2c_init();
}

static int i2c_idle(void)
{
    uint16_t t = I2C_TO;
    while ((I2C1CON & 0x001F) || I2C1STATbits.TRSTAT) { if (!--t) return -1; }
    return 0;
}

static int i2c_start(void)
{
    uint16_t t = I2C_TO;
    if (i2c_idle()) return -1;
    I2C1CONbits.SEN = 1;
    while (I2C1CONbits.SEN) { if (!--t) return -1; }
    return 0;
}

static int i2c_restart(void)
{
    uint16_t t = I2C_TO;
    if (i2c_idle()) return -1;
    I2C1CONbits.RSEN = 1;
    while (I2C1CONbits.RSEN) { if (!--t) return -1; }
    return 0;
}

static void i2c_stop(void)
{
    uint16_t t = I2C_TO;
    if (i2c_idle()) return;
    I2C1CONbits.PEN = 1;
    while (I2C1CONbits.PEN) { if (!--t) return; }
}

static int i2c_write(uint8_t b)
{
    uint16_t t = I2C_TO;
    if (i2c_idle()) return -1;
    I2C1TRN = b;
    while (I2C1STATbits.TRSTAT) { if (!--t) return -1; }
    return I2C1STATbits.ACKSTAT ? -1 : 0;       /* -1 = NACK */
}

static int i2c_read(uint8_t *b, uint8_t ack)
{
    uint16_t t = I2C_TO;
    if (i2c_idle()) return -1;
    I2C1CONbits.RCEN = 1;
    while (I2C1CONbits.RCEN) { if (!--t) return -1; }
    *b = (uint8_t)I2C1RCV;
    I2C1CONbits.ACKDT = ack ? 0 : 1;            /* ACK all but the last byte */
    I2C1CONbits.ACKEN = 1;
    t = I2C_TO;
    while (I2C1CONbits.ACKEN) { if (!--t) return -1; }
    return 0;
}

static int tp_read(uint8_t reg, uint8_t *buf, uint8_t n)
{
    int ok = -1;
    if (i2c_start()) goto done;
    if (i2c_write(TP_ADDR << 1)) goto done;
    if (i2c_write(reg)) goto done;
    if (i2c_restart()) goto done;
    if (i2c_write((TP_ADDR << 1) | 1)) goto done;
    while (n) {
        if (i2c_read(buf++, n > 1)) goto done;
        n--;
    }
    ok = 0;
done:
    i2c_stop();
    if (ok) i2c_reset();
    return ok;
}

static int tp_write(uint8_t reg, uint8_t val)
{
    int ok = -1;
    if (i2c_start()) goto done;
    if (i2c_write(TP_ADDR << 1)) goto done;
    if (i2c_write(reg)) goto done;
    if (i2c_write(val)) goto done;
    ok = 0;
done:
    i2c_stop();
    if (ok) i2c_reset();
    return ok;
}

/* Reset the CST816S and keep it awake. Returns chip ID (0xB4/B5/B6) or -1 */
static int tp_init(void)
{
    uint8_t id = 0;
    i2c_init();
    TP_RST_LAT = 0;  __delay_ms(10);
    TP_RST_LAT = 1;  __delay_ms(100);
    tp_write(0xFE, 0x01);                 /* DisAutoSleep: stay awake */
    if (tp_read(0xA7, &id, 1)) return -1; /* ChipID */
    return id;
}

/* Returns -1 on I2C error, 0 when not touched, 1 when touched (x, y set) */
static int tp_get(int16_t *x, int16_t *y)
{
    uint8_t r[6];                          /* regs 0x01..0x06 */
    int16_t tx, ty, t;
    if (tp_read(0x01, r, 6)) return -1;
    if ((r[1] & 0x0F) == 0) return 0;      /* finger count */
    tx = ((int16_t)(r[2] & 0x0F) << 8) | r[3];
    ty = ((int16_t)(r[4] & 0x0F) << 8) | r[5];
#if TOUCH_SWAP_XY
    t = tx; tx = ty; ty = t;
#endif
#if TOUCH_FLIP_X
    tx = LCD_W - 1 - tx;
#endif
#if TOUCH_FLIP_Y
    ty = LCD_H - 1 - ty;
#endif
    (void)t;
    *x = tx;
    *y = ty;
    return 1;
}

/* ========================================================================
 * Measurement engine (ADC interrupt)
 * ====================================================================== */
#define PWM_PR      249        /* 16 MHz / 250 = 64 kHz PWM            */
#define PWM_MID     125
#define ADC_PR      124        /* 16 MHz / 125 = 128 kHz ADC trigger   */
#define N_CYC       64         /* cycles per measurement (64 ms)       */
#define F_TEST      1000.0f
#define PI_F        3.14159265f
#define OMEGA       (2.0f * PI_F * F_TEST)

/* Accumulator value for a sine of 1 ADC count peak:
 * 32767 * (64 samples * 64 cycles) / 2 */
#define ACC_PER_COUNT  6.71e7f

static int16_t  REF[128];      /* 32767 * sin(2*pi*m/128)   */
static uint16_t DUTY[64];      /* OC1 duty for each step    */

static volatile uint8_t p_idx;
static volatile uint8_t acc_req, acc_run, acc_done, cyc_cnt, clip;
static int32_t pdI, pdQ, piI, piQ;            /* per-cycle partial sums */
static volatile int64_t tdI, tdQ, tiI, tiQ;   /* totals over N_CYC      */

void __attribute__((interrupt, no_auto_psv)) _ADC1Interrupt(void)
{
    uint16_t rd = ADC1BUF0;        /* AN9  V_DUT */
    uint16_t ri = ADC1BUF1;        /* AN10 V_I   */
    uint8_t p = p_idx;

    IFS0bits.AD1IF = 0;
    OC1RS = DUTY[p];

    if (acc_run) {
        int16_t vd = (int16_t)rd - 512;
        int16_t vi = (int16_t)ri - 512;
        uint8_t m = (uint8_t)(p << 1);   /* V_DUT at even, V_I at odd steps */

        pdI += __builtin_mulss(vd, REF[m]);
        pdQ += __builtin_mulss(vd, REF[(m + 32) & 127]);
        piI += __builtin_mulss(vi, REF[m + 1]);
        piQ += __builtin_mulss(vi, REF[(m + 33) & 127]);

        if (rd > 1018 || rd < 5 || ri > 1018 || ri < 5) clip = 1;

        if (p == 63) {
            tdI += pdI; tdQ += pdQ; tiI += piI; tiQ += piQ;
            pdI = pdQ = piI = piQ = 0;
            if (++cyc_cnt >= N_CYC) { acc_run = 0; acc_done = 1; }
        }
    } else if (acc_req && p == 63) {
        acc_req = 0;
        pdI = pdQ = piI = piQ = 0;
        tdI = tdQ = tiI = tiQ = 0;
        cyc_cnt = 0;
        clip = 0;
        acc_run = 1;                     /* starts at step 0 */
    }

    p_idx = (p + 1) & 63;
}

/* Simple averaged single-channel read, used before the meter starts */
static uint16_t adc_read_avg(uint8_t ch, uint8_t n)
{
    uint32_t sum = 0;
    uint8_t i;
    uint16_t t;

    AD1CON1 = 0x00E0;      /* SSRC = auto convert, manual sample start */
    AD1CON2 = 0;
    AD1CON3 = 0x1F02;      /* SAMC = 31 TAD, TAD = 3 Tcy               */
    AD1CHS  = ch;
    AD1CSSL = 0;
    AD1CON1bits.ADON = 1;
    __delay_us(20);
    for (i = 0; i < n; i++) {
        AD1CON1bits.DONE = 0;
        AD1CON1bits.SAMP = 1;
        t = 20000;
        while (!AD1CON1bits.DONE && --t) { }
        sum += ADC1BUF0;
    }
    AD1CON1bits.ADON = 0;
    return (uint16_t)(sum / n);
}

/* Timer2 PWM time base: OC1 = sine output (idles at mid-scale until the
 * ADC interrupt starts stepping it), OC2 = LCD backlight */
static void pwm_init(void)
{
    T2CON = 0;
    TMR2 = 0;
    PR2 = PWM_PR;
    OC1CON = 0;
    OC1R = OC1RS = PWM_MID;
    OC1CON = 0x0006;                                 /* PWM mode, Timer2 */
    OC2CON = 0;
    OC2R = OC2RS = (uint16_t)((PWM_PR + 1UL) * BACKLIGHT_PCT / 100UL);
    OC2CON = 0x0006;
    T2CONbits.TON = 1;
}

static void meter_hw_init(void)
{
    uint8_t i;

    for (i = 0; i < 128; i++)
        REF[i] = (int16_t)floorf(32767.0f * sinf(2.0f * PI_F * i / 128.0f) + 0.5f);
    for (i = 0; i < 64; i++)
        DUTY[i] = (uint16_t)(PWM_MID + (int16_t)floorf(SINE_AMPL * sinf(2.0f * PI_F * i / 64.0f) + 0.5f));

    /* Timer3: ADC trigger */
    T3CON = 0;
    TMR3 = 0;
    PR3 = ADC_PR;

    /* ADC: alternate AN9 / AN10, interrupt after each pair */
    AD1CON1 = 0x0044;      /* integer, SSRC = Timer3, ASAM on          */
    AD1CON2 = 0x0005;      /* AVDD/AVSS, SMPI = 2 conversions, ALTS on */
    AD1CON3 = 0x0002;      /* TAD = 3 Tcy = 187.5 ns                   */
    AD1CHS  = 0x0A09;      /* MUX A = AN9, MUX B = AN10                */
    AD1CSSL = 0;
    IFS0bits.AD1IF = 0;
    IPC3bits.AD1IP = 5;
    IEC0bits.AD1IE = 1;
    AD1CON1bits.ADON = 1;

    TMR3 = 0;
    T3CONbits.TON = 1;
}

/* ========================================================================
 * Complex maths
 * ====================================================================== */
typedef struct { float re, im; } cplx;

static cplx c_sub(cplx a, cplx b) { cplx r = { a.re - b.re, a.im - b.im }; return r; }
static cplx c_mul(cplx a, cplx b) { cplx r = { a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re }; return r; }
static float c_abs(cplx a) { return sqrtf(a.re * a.re + a.im * a.im); }
static cplx c_div(cplx a, cplx b)
{
    float d = b.re * b.re + b.im * b.im;
    cplx r = { (a.re * b.re + a.im * b.im) / d, (a.im * b.re - a.re * b.im) / d };
    return r;
}
static cplx c_inv(cplx a) { cplx one = { 1.0f, 0.0f }; return c_div(one, a); }

/* ========================================================================
 * One measurement
 * ====================================================================== */
#define MEAS_OK    0
#define MEAS_OPEN  1           /* almost no current: leads open */

#define SIG_OK     0
#define SIG_LOW_Z  1           /* V_DUT very small: low accuracy  */
#define SIG_HIGH_Z 2           /* V_I very small: low accuracy    */
#define LOW_SIG_COUNTS 4.0f

static uint8_t last_clip, last_sig;

static void meas_start(void)
{
    acc_done = 0;
    acc_req = 1;
}

/* Call after acc_done. Returns raw (uncorrected) impedance in *zm. */
static int meas_result(cplx *zm)
{
    cplx vd, vi, rot, ratio;
    float lag = PHASE_LAG_I_DEG * PI_F / 180.0f;
    float ad, ai;

    vd.re = (float)tdI;  vd.im = (float)tdQ;
    vi.re = (float)tiI;  vi.im = (float)tiQ;
    last_clip = clip;

    ad = c_abs(vd) / ACC_PER_COUNT;     /* amplitudes in ADC counts */
    ai = c_abs(vi) / ACC_PER_COUNT;
    last_sig = (ai < LOW_SIG_COUNTS) ? SIG_HIGH_Z :
               (ad < LOW_SIG_COUNTS) ? SIG_LOW_Z : SIG_OK;

    if (ai < 0.5f) return MEAS_OPEN;

    rot.re = cosf(lag);  rot.im = sinf(lag);
    vi = c_mul(vi, rot);

    ratio = c_div(vd, vi);
    zm->re = DIFF_GAIN * RS_OHMS * ratio.re;
    zm->im = DIFF_GAIN * RS_OHMS * ratio.im;
    return MEAS_OK;
}

/* ========================================================================
 * Open / short compensation
 *   Zc   = Zm - Zs
 *   Zdut = Zc / (1 - Zc * Yo),   Yo = 1 / (Zo - Zs)
 * ====================================================================== */
static cplx Zs = { 0.0f, 0.0f };     /* short residual    */
static cplx Zo = { 0.0f, 0.0f };     /* open measurement  */
static cplx Yo = { 0.0f, 0.0f };
static uint8_t have_short, have_open, open_inf;

static void update_yo(void)
{
    if (!have_open || open_inf) { Yo.re = Yo.im = 0.0f; return; }
    Yo = c_inv(c_sub(Zo, Zs));
}

static cplx compensate(cplx zm)
{
    cplx zc = c_sub(zm, Zs);
    cplx one = { 1.0f, 0.0f };
    return c_div(zc, c_sub(one, c_mul(zc, Yo)));
}

/* ------------------------------------------------------------------------
 * Calibration storage in program flash.
 * One erase page (512 instructions) is reserved and kept away from the
 * configuration words at the end of flash. Only the low 16 bits of each
 * instruction word are used.
 * ---------------------------------------------------------------------- */
#if SAVE_CAL_TO_FLASH
#define FLASH_PAGE_INSTR  512
#define FLASH_ROW_INSTR   64
#define CAL_MAGIC         0xCA1B
#define CAL_WORDS         12

static const uint16_t __attribute__((space(prog), aligned(FLASH_PAGE_INSTR * 2)))
    cal_flash[FLASH_PAGE_INSTR] = { 0xFFFF };

typedef union {
    struct {
        uint16_t magic;
        uint16_t flags;          /* bit0 short, bit1 open, bit2 open_inf */
        float zs_re, zs_im, zo_re, zo_im;
        uint16_t spare;
        uint16_t check;
    } s;
    uint16_t w[CAL_WORDS];
} cal_rec;

static uint16_t cal_checksum(const cal_rec *r)
{
    uint16_t c = 0x5A5A;
    uint8_t i;
    for (i = 0; i < CAL_WORDS - 1; i++) c = (uint16_t)((c << 1) | (c >> 15)) ^ r->w[i];
    return c;
}

static void cal_load(void)
{
    cal_rec r;
    uint16_t off = __builtin_tbloffset(&cal_flash[0]);
    uint8_t i;

    TBLPAG = __builtin_tblpage(&cal_flash[0]);
    for (i = 0; i < CAL_WORDS; i++) r.w[i] = __builtin_tblrdl(off + 2 * i);

    if (r.s.magic != CAL_MAGIC || r.s.check != cal_checksum(&r)) return;

    have_short = (r.s.flags & 1) ? 1 : 0;
    have_open  = (r.s.flags & 2) ? 1 : 0;
    open_inf   = (r.s.flags & 4) ? 1 : 0;
    Zs.re = r.s.zs_re;  Zs.im = r.s.zs_im;
    Zo.re = r.s.zo_re;  Zo.im = r.s.zo_im;
    update_yo();
}

static void cal_save(void)
{
    cal_rec r;
    uint16_t off = __builtin_tbloffset(&cal_flash[0]);
    uint8_t i;

    memset(&r, 0, sizeof(r));
    r.s.magic = CAL_MAGIC;
    r.s.flags = (have_short ? 1 : 0) | (have_open ? 2 : 0) | (open_inf ? 4 : 0);
    r.s.zs_re = Zs.re;  r.s.zs_im = Zs.im;
    r.s.zo_re = Zo.re;  r.s.zo_im = Zo.im;
    r.s.check = cal_checksum(&r);

    /* erase the page */
    TBLPAG = __builtin_tblpage(&cal_flash[0]);
    NVMCON = 0x4042;
    __builtin_tblwtl(off, 0xFFFF);
    __builtin_write_NVM();
    while (NVMCONbits.WR) { }

    /* program the first row (64 instructions) */
    TBLPAG = __builtin_tblpage(&cal_flash[0]);
    NVMCON = 0x4001;
    for (i = 0; i < FLASH_ROW_INSTR; i++) {
        __builtin_tblwtl(off + 2 * i, (i < CAL_WORDS) ? r.w[i] : 0xFFFF);
        __builtin_tblwth(off + 2 * i, 0xFF);
    }
    __builtin_write_NVM();
    while (NVMCONbits.WR) { }
    NVMCONbits.WREN = 0;
}
#else
static void cal_load(void) { }
static void cal_save(void) { }
#endif

/* ========================================================================
 * Number formatting
 * ====================================================================== */
static const int32_t P10[5] = { 1, 10, 100, 1000, 10000 };

static void fmt_digits(char *out, uint8_t neg, int32_t n, uint8_t dec)
{
    int32_t ip = n / P10[dec], fp = n % P10[dec];
    const char *sg = neg ? "-" : "";
    switch (dec) {
    case 0:  sprintf(out, "%s%ld", sg, (long)ip); break;
    case 1:  sprintf(out, "%s%ld.%01ld", sg, (long)ip, (long)fp); break;
    case 2:  sprintf(out, "%s%ld.%02ld", sg, (long)ip, (long)fp); break;
    case 3:  sprintf(out, "%s%ld.%03ld", sg, (long)ip, (long)fp); break;
    default: sprintf(out, "%s%ld.%04ld", sg, (long)ip, (long)fp); break;
    }
}

/* 4 significant digits with an SI prefix, e.g. "100.0nF" */
static void fmt_eng(char *out, float v, const char *unit)
{
    static const char pfx[8] = { 'p', 'n', (char)CH_MU, 'm', 0, 'k', 'M', 'G' };
    int8_t k = 0;
    uint8_t neg = 0, dec;
    int32_t n;
    char *e;

    if (!(v == v) || v > 1e12f || v < -1e12f) { strcpy(out, "----"); return; }
    if (v < 0.0f) { neg = 1; v = -v; }
    if (v < 1e-12f) { strcpy(out, "0.000"); strcat(out, unit); return; }

    while (v >= 1000.0f && k < 3) { v /= 1000.0f; k++; }
    while (v < 1.0f && k > -4)    { v *= 1000.0f; k--; }

    dec = (v >= 100.0f) ? 1 : (v >= 10.0f) ? 2 : 3;
    n = (int32_t)(v * P10[dec] + 0.5f);
    if (n >= 10000L) { n = (n + 5) / 10; dec--; }
    if (dec == 0 && k < 3) { k++; n = 1000; dec = 3; }

    fmt_digits(out, neg, n, dec);
    e = out + strlen(out);
    if (pfx[k + 4]) *e++ = pfx[k + 4];
    *e = 0;
    strcat(out, unit);
}

/* Plain number, 4 significant digits (for D and Q) */
static void fmt_num(char *out, float v)
{
    uint8_t neg = 0, dec;
    if (!(v == v) || v > 1e9f || v < -1e9f) { strcpy(out, "----"); return; }
    if (v < 0.0f) { neg = 1; v = -v; }
    dec = (v >= 1000.0f) ? 0 : (v >= 100.0f) ? 1 : (v >= 10.0f) ? 2 : (v >= 1.0f) ? 3 : 4;
    fmt_digits(out, neg, (int32_t)(v * P10[dec] + 0.5f), dec);
}

/* ========================================================================
 * Screen layout (rows chosen to fit inside the round panel)
 * ====================================================================== */
static uint8_t parallel_mode;

#define Y_MODE   24
#define Y_NAME   50
#define Y_MAIN   74
#define Y_Z      116
#define Y_PH     138
#define Y_DQ     160
#define Y_ESR    182
#define Y_STAT   208

static void draw_mode(void)
{
    lcd_line(Y_MODE, parallel_mode ? "PARALLEL" : "SERIES", 8, C_YELLOW, C_BLACK, 2);
}

static void draw_status(const char *s, uint16_t col)
{
    lcd_line(Y_STAT, s, 20, col, C_BLACK, 1);
}

static void draw_state_line(void)
{
    if (last_clip)                      draw_status("INPUT CLIPPING", C_RED);
    else if (last_sig == SIG_HIGH_Z)    draw_status("HIGH Z: LOW ACCURACY", C_ORANGE);
    else if (last_sig == SIG_LOW_Z)     draw_status("LOW Z: LOW ACCURACY", C_ORANGE);
    else if (have_short && have_open)   draw_status("CAL: SHORT+OPEN", C_GREEN);
    else if (have_short)                draw_status("CAL: SHORT ONLY", C_ORANGE);
    else if (have_open)                 draw_status("CAL: OPEN ONLY", C_ORANGE);
    else                                draw_status("HOLD 2S TO CAL", C_GREY);
}

static void clear_details(void)
{
    lcd_line(Y_Z,   "", 13, C_WHITE, C_BLACK, 2);
    lcd_line(Y_PH,  "", 13, C_WHITE, C_BLACK, 2);
    lcd_line(Y_DQ,  "", 13, C_WHITE, C_BLACK, 2);
    lcd_line(Y_ESR, "", 13, C_WHITE, C_BLACK, 2);
}

static void draw_open(void)
{
    lcd_line(Y_NAME, "", 11, C_WHITE, C_BLACK, 2);
    lcd_line(Y_MAIN, "OPEN", 8, C_ORANGE, C_BLACK, 4);
    clear_details();
}

static void draw_rp_or_esr(char *v, char *s, float R, float G)
{
    if (parallel_mode) { fmt_eng(v, G != 0.0f ? 1.0f / G : 1e12f, CH_OHM); strcpy(s, "Rp "); }
    else               { fmt_eng(v, R, CH_OHM); strcpy(s, "ESR "); }
    strcat(s, v);
    lcd_line(Y_ESR, s, 13, C_WHITE, C_BLACK, 2);
}

static void draw_result(cplx z)
{
    char v[20], s[24];
    float R = z.re, X = z.im, mag = c_abs(z);
    float ph = atan2f(X, R) * 180.0f / PI_F;
    cplx y = c_inv(z);
    float G = y.re, B = y.im;
    float D = (X != 0.0f) ? fabsf(R / X) : 1e9f;   /* same for both models */

    if (mag > 20e6f) { draw_open(); return; }

    if (fabsf(ph) < 5.0f) {
        /* resistor */
        lcd_line(Y_NAME, "RESISTANCE", 11, C_WHITE, C_BLACK, 2);
        fmt_eng(v, parallel_mode ? (G != 0.0f ? 1.0f / G : 1e12f) : R, CH_OHM);
        lcd_line(Y_MAIN, v, 8, C_WHITE, C_BLACK, 4);
        if (X < 0.0f) { fmt_eng(v, -1.0f / (OMEGA * X), "F"); strcpy(s, "C "); }
        else          { fmt_eng(v, X / OMEGA, "H");            strcpy(s, "L "); }
        strcat(s, v);
        lcd_line(Y_DQ, s, 13, C_GREY, C_BLACK, 2);
        lcd_line(Y_ESR, "", 13, C_WHITE, C_BLACK, 2);
    } else if (X < 0.0f) {
        /* capacitor */
        lcd_line(Y_NAME, "CAPACITANCE", 11, C_WHITE, C_BLACK, 2);
        if (parallel_mode) fmt_eng(v, B / OMEGA, "F");
        else               fmt_eng(v, -1.0f / (OMEGA * X), "F");
        lcd_line(Y_MAIN, v, 8, C_CYAN, C_BLACK, 4);
        fmt_num(v, D);
        strcpy(s, "D "); strcat(s, v);
        lcd_line(Y_DQ, s, 13, C_WHITE, C_BLACK, 2);
        draw_rp_or_esr(v, s, R, G);
    } else {
        /* inductor */
        lcd_line(Y_NAME, "INDUCTANCE", 11, C_WHITE, C_BLACK, 2);
        if (parallel_mode) fmt_eng(v, -1.0f / (OMEGA * B), "H");
        else               fmt_eng(v, X / OMEGA, "H");
        lcd_line(Y_MAIN, v, 8, C_MAGENTA, C_BLACK, 4);
        fmt_num(v, D > 0.0f ? 1.0f / D : 1e9f);
        strcpy(s, "Q "); strcat(s, v);
        lcd_line(Y_DQ, s, 13, C_WHITE, C_BLACK, 2);
        draw_rp_or_esr(v, s, R, G);
    }

    fmt_eng(v, mag, CH_OHM);
    strcpy(s, "|Z| "); strcat(s, v);
    lcd_line(Y_Z, s, 13, C_GREY, C_BLACK, 2);

    {
        int32_t t = (int32_t)(fabsf(ph) * 10.0f + 0.5f);
        sprintf(s, "PH %s%ld.%ld" CH_DEG, ph < 0.0f ? "-" : "", (long)(t / 10), (long)(t % 10));
        lcd_line(Y_PH, s, 13, C_GREY, C_BLACK, 2);
    }
}

/* ========================================================================
 * Touch: tap and 2-second hold
 * ====================================================================== */
#define EV_NONE 0
#define EV_TAP  1
#define EV_HOLD 2

static uint8_t touch_down, hold_fired;
static uint32_t t_down;

static uint8_t touch_poll(void)
{
    int16_t x, y;
    int r = tp_get(&x, &y);
    uint32_t now = millis();

    if (r < 0) return EV_NONE;
    if (r == 1) {
        if (!touch_down) { touch_down = 1; hold_fired = 0; t_down = now; }
        else if (!hold_fired && now - t_down >= 2000) { hold_fired = 1; return EV_HOLD; }
    } else if (touch_down) {
        touch_down = 0;
        if (!hold_fired && now - t_down >= 30 && now - t_down < 1000) return EV_TAP;
    }
    return EV_NONE;
}

/* Run one 64 ms measurement, polling touch while it runs */
static int measure_blocking(cplx *zm, uint8_t *ev)
{
    uint32_t t = 0;
    meas_start();
    while (!acc_done) {
        uint32_t now = millis();
        if (ev && now - t >= 15) {
            uint8_t e;
            t = now;
            e = touch_poll();
            if (e) *ev = e;
        }
    }
    return meas_result(zm);
}

/* ========================================================================
 * Calibration
 * ====================================================================== */
#define CAL_N        8
#define SHORT_MAX    50.0f       /* Ohm */
#define OPEN_MIN     200e3f      /* Ohm */

static void calibrate(void)
{
    cplx acc = { 0.0f, 0.0f }, zm, za;
    uint8_t i, opens = 0, good = 0, ok = 0;

    draw_status("CALIBRATING...", C_YELLOW);

    for (i = 0; i < CAL_N; i++) {
        if (measure_blocking(&zm, 0) == MEAS_OPEN) { opens++; continue; }
        acc.re += zm.re;
        acc.im += zm.im;
        good++;
    }

    if (opens > CAL_N / 2) {
        have_open = 1; open_inf = 1; ok = 1;
        update_yo();
        draw_status("OPEN CAL DONE", C_GREEN);
    } else if (good) {
        za.re = acc.re / good;
        za.im = acc.im / good;
        if (c_abs(za) < SHORT_MAX) {
            Zs = za; have_short = 1; ok = 1;
            update_yo();
            draw_status("SHORT CAL DONE", C_GREEN);
        } else if (c_abs(za) > OPEN_MIN) {
            Zo = za; have_open = 1; open_inf = 0; ok = 1;
            update_yo();
            draw_status("OPEN CAL DONE", C_GREEN);
        } else {
            draw_status("CAL FAIL: SHORT/OPEN", C_RED);
        }
    } else {
        draw_status("CAL FAIL", C_RED);
    }

    if (ok) cal_save();

    /* wait for the finger to lift so the release is not read as a tap */
    {
        uint32_t t0 = millis();
        int16_t x, y;
        while (tp_get(&x, &y) == 1 && millis() - t0 < 5000) __delay_ms(20);
        touch_down = 0;
    }
    __delay_ms(800);
}

/* ========================================================================
 * Start-up check of V_BIAS (AN11) and the main loop
 * ====================================================================== */
static void startup_screen(void)
{
    char s[24];
    uint16_t raw = adc_read_avg(11, 64);
    uint16_t mv = (uint16_t)((uint32_t)raw * 3300UL / 1023UL);

    lcd_fill(C_BLACK);
    lcd_line(70, "LCR METER", 9, C_WHITE, C_BLACK, 3);
    lcd_line(106, "1 kHz", 5, C_GREY, C_BLACK, 2);
    sprintf(s, "V_BIAS %u.%02u V", mv / 1000, (mv % 1000) / 10);
    if (mv < 1450 || mv > 1850) {
        lcd_line(136, s, 14, C_RED, C_BLACK, 2);
        lcd_line(160, "CHECK U4 / OP-AMP 3V3", 21, C_RED, C_BLACK, 1);
        __delay_ms(3000);
    } else {
        lcd_line(136, s, 14, C_GREEN, C_BLACK, 2);
        __delay_ms(1200);
    }
}

static void run_meter(void)
{
    cplx zm, z, zf = { 0.0f, 0.0f };
    uint8_t have_f = 0;

    pwm_init();                  /* backlight on, V_A at 1.65 V */
    lcd_init();
    tp_init();
    startup_screen();            /* reads V_BIAS before the ADC is set up */
    cal_load();
    meter_hw_init();             /* starts the 1 kHz sine and sampling */

    lcd_fill(C_BLACK);
    draw_mode();
    __delay_ms(50);              /* let the filter settle */

    for (;;) {
        uint8_t ev = EV_NONE;
        int st = measure_blocking(&zm, &ev);

        if (ev == EV_HOLD) { calibrate(); have_f = 0; continue; }
        if (ev == EV_TAP)  { parallel_mode = !parallel_mode; draw_mode(); }

        if (st == MEAS_OPEN) {
            have_f = 0;
            draw_open();
            draw_state_line();
            continue;
        }

        z = compensate(zm);

        /* light smoothing; restart when the reading jumps by more than 5% */
        if (have_f && c_abs(c_sub(z, zf)) < 0.05f * c_abs(zf)) {
            zf.re = 0.7f * zf.re + 0.3f * z.re;
            zf.im = 0.7f * zf.im + 0.3f * z.im;
        } else {
            zf = z;
            have_f = 1;
        }

        draw_result(zf);
        draw_state_line();
    }
}

int main(void)
{
    clock_init();
    pins_init();
    timer1_init();
    spi_init();
    run_meter();
    for (;;) { }
    return 0;
}
