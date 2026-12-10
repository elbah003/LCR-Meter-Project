/*
 * main.c  -  EE 3951W LCR meter
 * PIC24FJ64GA002 + Waveshare 1.28" round touch LCD
 *   Display: GC9A01, 240x240, 4-wire SPI (SPI1 through PPS)
 *   Touch:   CST816S, I2C address 0x15 (I2C1 on the primary pins)
 *
 * ONE FILE, TWO PROGRAMS
 *   Set APP_MODE below:
 *     APP_LCD_TEST : display + touch bring-up test
 *     APP_METER    : the LCR meter
 *   This must be the ONLY .c file in the MPLAB X project (remove lcd_test.c
 *   and any other copies), then use Clean and Build.
 *
 * Toolchain: XC16, device PIC24FJ64GA002.
 * Recommended: Project Properties > xc16-gcc > Option categories:
 * Optimizations > Optimization level 1 (free in XC16). The meter's 64 kHz
 * ADC interrupt fits at -O0, but the screen redraws faster at -O1.
 *
 * Pin map (28-pin package)
 *   pin  2  RA0         LCD_RST
 *   pin 11  RB4         TP_INT   (input, not required by this code)
 *   pin 12  RA4         TP_RST
 *   pin 14  RB5         LCD_DC
 *   pin 15  RB6 / RP6   OC1 sine PWM (64 kHz carrier, 1 kHz sine)
 *   pin 16  RB7 / RP7   SCK1  -> LCD_SCLK
 *   pin 17  RB8         SCL1  -> TP_SCL
 *   pin 18  RB9         SDA1  -> TP_SDA
 *   pin 21  RB10 / RP10 SDO1  -> LCD_MOSI
 *   pin 22  RB11 / RP11 OC2 backlight PWM (meter) / GPIO high (test)
 *   pin 23  RB12        LCD_CS
 *   pin 25  RB14 / AN10 V_I   (current sense diff amp output)
 *   pin 26  RB15 / AN9  V_DUT
 *   Module MISO: leave unconnected.
 */

#define APP_LCD_TEST 1
#define APP_METER    2
#define APP_MODE     APP_LCD_TEST     /* <<< change to APP_METER for the meter */

#define FCY 16000000UL
#include <xc.h>
#include <libpic30.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

/* ------------------------------------------------------------------------
 * Configuration bits (8 MHz crystal, HS + 4x PLL = 32 MHz, Fcy = 16 MHz)
 * If XC16 rejects a name, generate the pragmas from
 * Window > Target Memory Views > Configuration Bits and paste them here.
 * ---------------------------------------------------------------------- */
#pragma config POSCMOD = HS        /* HS crystal                         */
#pragma config I2C1SEL = PRI       /* I2C1 on SCL1/SDA1 = RB8/RB9        */
#pragma config IOL1WAY = OFF       /* PPS can be changed more than once  */
#pragma config OSCIOFNC = OFF      /* OSCO used by the crystal           */
#pragma config FCKSM = CSDCMD      /* clock switch and monitor off       */
#pragma config FNOSC = PRIPLL      /* primary oscillator with PLL        */
#pragma config IESO = OFF
#pragma config WDTPS = PS32768
#pragma config FWPSA = PR128
#pragma config WINDIS = OFF
#pragma config FWDTEN = OFF        /* watchdog off                       */
#pragma config ICS = PGx1          /* program/debug on PGC1/PGD1         */
#pragma config GWRP = OFF
#pragma config GCP = OFF
#pragma config JTAGEN = OFF        /* frees RA0/RA1/RB8/RB9 etc.         */

/* ------------------------------------------------------------------------
 * Settings you may need to change
 * ---------------------------------------------------------------------- */
#define SPI_SPRE      4      /* 4 -> 4 MHz SCK (safe on jumper wires), 6 -> 8 MHz */
#define I2C_100KHZ    1      /* 1 -> 100 kHz (safe), 0 -> 400 kHz                 */

#define MADCTL_VAL    0x08   /* GC9A01 memory access control.
                                Red/blue swapped: 0x00.  Mirrored/rotated: try
                                0x48, 0x88, 0xC8, 0x28, 0x68                    */
#define LCD_INVERT    1      /* this panel needs inversion ON. Colours look
                                inverted (black shows white)? set 0             */

#define TOUCH_SWAP_XY 0      /* if the dot does not follow your finger, */
#define TOUCH_FLIP_X  0      /* adjust these three to match MADCTL_VAL  */
#define TOUCH_FLIP_Y  0

/* Meter constants */
#define RS_OHMS          1000.0f  /* measured value of the sense resistor R11 */
#define DIFF_GAIN        1.5f     /* V_I = 1.5*(V_A - V_DUT) + V_BIAS         */
#define PHASE_LAG_I_DEG  0.0f     /* trim with a known film capacitor         */
#define SINE_AMPL        76       /* PWM counts out of 125. 76 gives 1.0 V
                                     peak if the output filter has unity gain */
#define BACKLIGHT_PCT    80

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
    AD1PCFG = 0xFFFF;          /* all digital; the meter re-enables AN9/AN10 */

    LATA = 0;
    LATB = 0;
    LCD_CS_LAT  = 1;
    LCD_RST_LAT = 1;
    LCD_DC_LAT  = 1;
    TP_RST_LAT  = 1;

    TRISAbits.TRISA0  = 0;     /* LCD_RST */
    TRISAbits.TRISA4  = 0;     /* TP_RST  */
    TRISBbits.TRISB4  = 1;     /* TP_INT  */
    TRISBbits.TRISB5  = 0;     /* LCD_DC  */
    TRISBbits.TRISB6  = 0;     /* OC1     */
    TRISBbits.TRISB7  = 0;     /* SCK1    */
    TRISBbits.TRISB10 = 0;     /* SDO1    */
    TRISBbits.TRISB11 = 0;     /* BL      */
    TRISBbits.TRISB12 = 0;     /* LCD_CS  */
    TRISBbits.TRISB14 = 1;     /* AN10    */
    TRISBbits.TRISB15 = 1;     /* AN9     */

    __builtin_write_OSCCONL(OSCCON & 0xBF);   /* unlock PPS */
    RPOR3bits.RP7R  = 8;                      /* RP7  = SCK1OUT */
    RPOR5bits.RP10R = 7;                      /* RP10 = SDO1    */
#if APP_MODE == APP_METER
    RPOR3bits.RP6R  = 18;                     /* RP6  = OC1     */
    RPOR5bits.RP11R = 19;                     /* RP11 = OC2     */
#endif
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
 * APP 1: display + touch test
 * ====================================================================== */
#if APP_MODE == APP_LCD_TEST

static void draw_test_screen(int tp_id)
{
    static const uint16_t bars[6] = { C_RED, C_YELLOW, C_GREEN, C_CYAN, C_BLUE, C_MAGENTA };
    char s[24];
    uint8_t i;

    lcd_fill(C_BLACK);
    lcd_fill_circle(120, 14, 10, C_RED);     /* top    */
    lcd_fill_circle(226, 120, 10, C_GREEN);  /* right  */
    lcd_fill_circle(120, 226, 10, C_BLUE);   /* bottom */
    lcd_fill_circle(14, 120, 10, C_WHITE);   /* left   */

    for (i = 0; i < 6; i++) lcd_fill_rect(48 + i * 24, 36, 24, 18, bars[i]);

    lcd_line(62, "GC9A01 OK", 9, C_WHITE, C_BLACK, 3);
    lcd_line(92, "240x240 ROUND", 13, C_CYAN, C_BLACK, 2);
    lcd_line(112, "small 5x7 text " CH_OHM " " CH_DEG, 19, C_GREY, C_BLACK, 1);

    if (tp_id < 0) strcpy(s, "TOUCH ID: NONE");
    else sprintf(s, "TOUCH ID: %02X", tp_id);
    lcd_line(170, s, 16, C_YELLOW, C_BLACK, 1);
}

static void run_lcd_test(void)
{
    static const uint16_t seq[5] = { C_RED, C_GREEN, C_BLUE, C_WHITE, C_BLACK };
    uint32_t t_count = 0, t_touch = 0;
    uint16_t count = 0;
    int tp_id;
    uint8_t i;
    char s[24];

    LCD_BL_LAT = 1;                       /* backlight on */
    lcd_init();
    for (i = 0; i < 5; i++) { lcd_fill(seq[i]); __delay_ms(500); }

    tp_id = tp_init();
    draw_test_screen(tp_id);

    for (;;) {
        uint32_t now = millis();

        if (now - t_count >= 100) {
            t_count = now;
            sprintf(s, "COUNT %u", count++);
            lcd_line(140, s, 12, C_GREEN, C_BLACK, 2);
        }

        if (now - t_touch >= 20) {
            int16_t x, y;
            int r;
            t_touch = now;
            r = tp_get(&x, &y);
            if (r < 0) {
                lcd_line(186, "I2C FAIL", 11, C_RED, C_BLACK, 2);
            } else if (r == 0) {
                lcd_line(186, "NO TOUCH", 11, C_GREY, C_BLACK, 2);
            } else {
                sprintf(s, "X%3d Y%3d", x, y);
                lcd_line(186, s, 11, C_WHITE, C_BLACK, 2);
                lcd_fill_circle(x, y, 3, C_WHITE);
            }
        }
    }
}

#endif /* APP_LCD_TEST */

/* ========================================================================
 * APP 2: LCR meter
 *
 * Test signal: OC1 PWM at 64 kHz (Timer2, PR2 = 249). The duty cycle steps
 * through a 64-point sine table once per ADC interrupt, so the filtered
 * output is exactly 1 kHz.
 *
 * Sampling: Timer3 (PR3 = 124) triggers the ADC at 128 kHz. MUX A = AN9
 * (V_DUT) and MUX B = AN10 (V_I) alternate, and the ADC interrupts after
 * every pair (64 kHz). Each channel gets 64 samples per 1 kHz cycle.
 *
 * Demodulation: each sample is multiplied by sine and cosine from a
 * 128-entry table. V_DUT uses even entries and V_I odd entries, which
 * accounts for the half-step between the two conversions. Accumulating
 * over exactly 64 whole cycles (64 ms) rejects DC and harmonics.
 *
 * Impedance: V_I = 1.5*(V_A - V_DUT) + V_BIAS, so the DUT current is
 * V_I / (1.5*RS) and Z = 1.5 * RS * (V_DUT phasor / V_I phasor).
 * ====================================================================== */
#if APP_MODE == APP_METER

#define PWM_PR      249        /* 16 MHz / 250 = 64 kHz */
#define PWM_MID     125
#define ADC_PR      124        /* 16 MHz / 125 = 128 kHz */
#define N_CYC       64         /* cycles per measurement (64 ms) */
#define F_TEST      1000.0f
#define OMEGA       (2.0f * 3.14159265f * F_TEST)

static int16_t  REF[128];      /* 32767 * sin(2*pi*m/128) */
static uint16_t DUTY[64];

static volatile uint8_t p_idx;
static volatile uint8_t acc_req, acc_run, acc_done, cyc_cnt, clip;
static int32_t pdI, pdQ, piI, piQ;            /* per-cycle partial sums */
static volatile int64_t tdI, tdQ, tiI, tiQ;   /* totals over N_CYC cycles */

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
        uint8_t m = (uint8_t)(p << 1);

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
        /* start a new window at the beginning of the next cycle */
        acc_req = 0;
        pdI = pdQ = piI = piQ = 0;
        tdI = tdQ = tiI = tiQ = 0;
        cyc_cnt = 0;
        clip = 0;
        acc_run = 1;
    }

    p_idx = (p + 1) & 63;
}

static void meter_hw_init(void)
{
    uint8_t i;

    for (i = 0; i < 128; i++)
        REF[i] = (int16_t)floorf(32767.0f * sinf(2.0f * 3.14159265f * i / 128.0f) + 0.5f);
    for (i = 0; i < 64; i++)
        DUTY[i] = (uint16_t)(PWM_MID + (int16_t)floorf(SINE_AMPL * sinf(2.0f * 3.14159265f * i / 64.0f) + 0.5f));

    AD1PCFG = 0xFFFF & ~((1u << 9) | (1u << 10));   /* AN9, AN10 analog */

    /* Timer2: PWM time base for OC1 (sine) and OC2 (backlight) */
    T2CON = 0;
    TMR2 = 0;
    PR2 = PWM_PR;
    OC1CON = 0;
    OC1R = OC1RS = PWM_MID;
    OC1CON = 0x0006;                                 /* PWM, Timer2 */
    OC2CON = 0;
    OC2R = OC2RS = (uint16_t)((PWM_PR + 1UL) * BACKLIGHT_PCT / 100UL);
    OC2CON = 0x0006;

    /* Timer3: ADC trigger */
    T3CON = 0;
    TMR3 = 0;
    PR3 = ADC_PR;

    /* ADC */
    AD1CON1 = 0x0044;      /* integer, SSRC = Timer3, ASAM on          */
    AD1CON2 = 0x0005;      /* AVDD/AVSS, SMPI = 2 conversions, ALTS on */
    AD1CON3 = 0x0002;      /* TAD = 3 Tcy = 187.5 ns                   */
    AD1CHS  = 0x0A09;      /* MUX A = AN9, MUX B = AN10                */
    AD1CSSL = 0;
    IFS0bits.AD1IF = 0;
    IPC3bits.AD1IP = 5;
    IEC0bits.AD1IE = 1;
    AD1CON1bits.ADON = 1;

    T2CONbits.TON = 1;
    T3CONbits.TON = 1;
}

/* ---------------- complex helpers ---------------- */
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

/* ---------------- measurement ---------------- */
#define MEAS_OK    0
#define MEAS_OPEN  1           /* almost no current: leads open */

/* One amplitude count gives about 6.7e7 in the accumulator */
#define VI_MIN     3.0e7f

static uint8_t last_clip;

static void meas_start(void)
{
    acc_done = 0;
    acc_req = 1;
}

/* Call after acc_done. Returns raw (uncorrected) impedance. */
static int meas_result(cplx *zm)
{
    cplx vd, vi, rot, ratio;
    float lag = PHASE_LAG_I_DEG * 3.14159265f / 180.0f;

    vd.re = (float)tdI;  vd.im = (float)tdQ;
    vi.re = (float)tiI;  vi.im = (float)tiQ;
    last_clip = clip;

    rot.re = cosf(lag);  rot.im = sinf(lag);
    vi = c_mul(vi, rot);

    if (c_abs(vi) < VI_MIN) return MEAS_OPEN;

    ratio = c_div(vd, vi);
    zm->re = DIFF_GAIN * RS_OHMS * ratio.re;
    zm->im = DIFF_GAIN * RS_OHMS * ratio.im;
    return MEAS_OK;
}

/* ---------------- open / short compensation ---------------- */
static cplx Zs = { 0.0f, 0.0f };     /* short residual   */
static cplx Zo = { 0.0f, 0.0f };     /* open measurement */
static uint8_t have_short, have_open, open_inf;
static cplx Yo = { 0.0f, 0.0f };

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

/* ---------------- number formatting ---------------- */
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

/* 4 significant digits with an SI prefix, e.g. "100.0nF", "1.592k" + Ohm */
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

    while (v >= 1000.0f && k < 3)  { v /= 1000.0f; k++; }
    while (v < 1.0f && k > -4)     { v *= 1000.0f; k--; }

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

/* Plain number, 4 significant digits, no prefix (for D, Q) */
static void fmt_num(char *out, float v)
{
    uint8_t neg = 0, dec;
    if (!(v == v) || v > 1e9f || v < -1e9f) { strcpy(out, "----"); return; }
    if (v < 0.0f) { neg = 1; v = -v; }
    dec = (v >= 1000.0f) ? 0 : (v >= 100.0f) ? 1 : (v >= 10.0f) ? 2 : (v >= 1.0f) ? 3 : 4;
    fmt_digits(out, neg, (int32_t)(v * P10[dec] + 0.5f), dec);
}

/* ---------------- display ---------------- */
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

static void draw_cal_status(void)
{
    if (last_clip)                      draw_status("INPUT CLIPPING", C_RED);
    else if (have_short && have_open)   draw_status("CAL: SHORT+OPEN", C_GREEN);
    else if (have_short)                draw_status("CAL: SHORT ONLY", C_ORANGE);
    else if (have_open)                 draw_status("CAL: OPEN ONLY", C_ORANGE);
    else                                draw_status("HOLD 2S TO CAL", C_GREY);
}

static void draw_open(void)
{
    lcd_line(Y_NAME, "", 11, C_WHITE, C_BLACK, 2);
    lcd_line(Y_MAIN, "OPEN", 8, C_ORANGE, C_BLACK, 4);
    lcd_line(Y_Z, "", 13, C_WHITE, C_BLACK, 2);
    lcd_line(Y_PH, "", 13, C_WHITE, C_BLACK, 2);
    lcd_line(Y_DQ, "", 13, C_WHITE, C_BLACK, 2);
    lcd_line(Y_ESR, "", 13, C_WHITE, C_BLACK, 2);
}

static void draw_result(cplx z)
{
    char v[20], s[24];
    float R = z.re, X = z.im, mag = c_abs(z);
    float ph = atan2f(X, R) * 180.0f / 3.14159265f;
    cplx y = c_inv(z);
    float G = y.re, B = y.im;
    float D = (X != 0.0f) ? fabsf(R / X) : 1e9f;   /* same in both models */

    if (mag > 20e6f) { draw_open(); return; }

    if (fabsf(ph) < 5.0f) {
        /* resistive */
        lcd_line(Y_NAME, "RESISTANCE", 11, C_WHITE, C_BLACK, 2);
        fmt_eng(v, parallel_mode ? (G != 0.0f ? 1.0f / G : 1e12f) : R, CH_OHM);
        lcd_line(Y_MAIN, v, 8, C_WHITE, C_BLACK, 4);
        fmt_eng(v, X / OMEGA, "H");
        if (X < 0.0f) fmt_eng(v, -1.0f / (OMEGA * X), "F");
        strcpy(s, X < 0.0f ? "C " : "L ");
        strcat(s, v);
        lcd_line(Y_DQ, s, 13, C_GREY, C_BLACK, 2);
        lcd_line(Y_ESR, "", 13, C_WHITE, C_BLACK, 2);
    } else if (X < 0.0f) {
        /* capacitive */
        lcd_line(Y_NAME, "CAPACITANCE", 11, C_WHITE, C_BLACK, 2);
        if (parallel_mode) fmt_eng(v, B / OMEGA, "F");
        else               fmt_eng(v, -1.0f / (OMEGA * X), "F");
        lcd_line(Y_MAIN, v, 8, C_CYAN, C_BLACK, 4);
        fmt_num(v, D);
        strcpy(s, "D ");   strcat(s, v);
        lcd_line(Y_DQ, s, 13, C_WHITE, C_BLACK, 2);
        if (parallel_mode) { fmt_eng(v, G != 0.0f ? 1.0f / G : 1e12f, CH_OHM); strcpy(s, "Rp "); }
        else               { fmt_eng(v, R, CH_OHM); strcpy(s, "ESR "); }
        strcat(s, v);
        lcd_line(Y_ESR, s, 13, C_WHITE, C_BLACK, 2);
    } else {
        /* inductive */
        lcd_line(Y_NAME, "INDUCTANCE", 11, C_WHITE, C_BLACK, 2);
        if (parallel_mode) fmt_eng(v, -1.0f / (OMEGA * B), "H");
        else               fmt_eng(v, X / OMEGA, "H");
        lcd_line(Y_MAIN, v, 8, C_MAGENTA, C_BLACK, 4);
        fmt_num(v, D > 0.0f ? 1.0f / D : 1e9f);
        strcpy(s, "Q ");   strcat(s, v);
        lcd_line(Y_DQ, s, 13, C_WHITE, C_BLACK, 2);
        if (parallel_mode) { fmt_eng(v, G != 0.0f ? 1.0f / G : 1e12f, CH_OHM); strcpy(s, "Rp "); }
        else               { fmt_eng(v, R, CH_OHM); strcpy(s, "ESR "); }
        strcat(s, v);
        lcd_line(Y_ESR, s, 13, C_WHITE, C_BLACK, 2);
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

/* ---------------- touch events ---------------- */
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

    if (r < 0) return EV_NONE;                 /* no touch chip: ignore */
    if (r == 1) {
        if (!touch_down) { touch_down = 1; hold_fired = 0; t_down = now; }
        else if (!hold_fired && now - t_down >= 2000) { hold_fired = 1; return EV_HOLD; }
    } else if (touch_down) {
        touch_down = 0;
        if (!hold_fired && now - t_down >= 30 && now - t_down < 1000) return EV_TAP;
    }
    return EV_NONE;
}

/* Run one measurement, polling touch while it runs */
static uint8_t measure_blocking(cplx *zm, int *status, uint8_t *ev)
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
    *status = meas_result(zm);
    return 0;
}

/* ---------------- calibration ---------------- */
#define CAL_N        8
#define SHORT_MAX    50.0f       /* Ohm  */
#define OPEN_MIN     200e3f      /* Ohm  */

static void calibrate(void)
{
    cplx acc = { 0.0f, 0.0f }, zm, za;
    uint8_t i, opens = 0, good = 0;
    int st;

    draw_status("CALIBRATING...", C_YELLOW);

    for (i = 0; i < CAL_N; i++) {
        measure_blocking(&zm, &st, 0);
        if (st == MEAS_OPEN) { opens++; continue; }
        acc.re += zm.re;
        acc.im += zm.im;
        good++;
    }

    if (opens > CAL_N / 2) {
        have_open = 1; open_inf = 1;
        update_yo();
        draw_status("OPEN CAL DONE", C_GREEN);
    } else if (good) {
        za.re = acc.re / good;
        za.im = acc.im / good;
        if (c_abs(za) < SHORT_MAX) {
            Zs = za; have_short = 1;
            update_yo();
            draw_status("SHORT CAL DONE", C_GREEN);
        } else if (c_abs(za) > OPEN_MIN) {
            Zo = za; have_open = 1; open_inf = 0;
            update_yo();
            draw_status("OPEN CAL DONE", C_GREEN);
        } else {
            draw_status("CAL FAIL: SHORT/OPEN", C_RED);
        }
    } else {
        draw_status("CAL FAIL", C_RED);
    }

    /* wait for the finger to lift so the release is not read as a tap */
    {
        uint32_t t0 = millis();
        int16_t x, y;
        while (tp_get(&x, &y) == 1 && millis() - t0 < 5000) __delay_ms(20);
        touch_down = 0;
    }
    __delay_ms(800);
}

/* ---------------- main loop ---------------- */
static void run_meter(void)
{
    cplx zm, z, zf = { 0.0f, 0.0f };
    uint8_t have_f = 0;
    int st;

    lcd_init();
    lcd_fill(C_BLACK);
    meter_hw_init();                 /* backlight comes on with OC2 */
    tp_init();

    lcd_line(90, "LCR METER", 9, C_WHITE, C_BLACK, 3);
    lcd_line(130, "1 kHz", 5, C_GREY, C_BLACK, 2);
    __delay_ms(1000);
    lcd_fill(C_BLACK);
    draw_mode();

    for (;;) {
        uint8_t ev = EV_NONE;
        measure_blocking(&zm, &st, &ev);

        if (ev == EV_HOLD) { calibrate(); have_f = 0; continue; }
        if (ev == EV_TAP)  { parallel_mode = !parallel_mode; draw_mode(); }

        if (st == MEAS_OPEN) {
            have_f = 0;
            draw_open();
            draw_cal_status();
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
        draw_cal_status();
    }
}

#endif /* APP_METER */

/* ========================================================================
 * main
 * ====================================================================== */
int main(void)
{
    clock_init();
    pins_init();
    timer1_init();
    spi_init();

#if APP_MODE == APP_LCD_TEST
    run_lcd_test();
#elif APP_MODE == APP_METER
    run_meter();
#else
#error "Set APP_MODE to APP_LCD_TEST or APP_METER"
#endif

    for (;;) { }
    return 0;
}
