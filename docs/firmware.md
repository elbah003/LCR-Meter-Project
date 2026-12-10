# Firmware setup

## Select one source

| Original upload | Repository copy | Actual default entry point |
| --- | --- | --- |
| `main.c` | `firmware/test/main.c` | `APP_MODE` is `APP_LCD_TEST`; display/touch test. Includes an alternate `APP_METER` mode. |
| `main (1).c` | `firmware/lcd-meter/main.c` | `main()` initializes the peripherals and calls `run_meter()`. Includes the LCD, touch, ADC/PWM measurement and flash calibration code. |

The user described the second file as the LCD work. Its contents also implement the complete meter loop. Both originals are preserved without changing their default behavior.

## MPLAB X / XC16

1. Create a standalone embedded project targeting **PIC24FJ64GA002** with the **XC16** compiler and your actual programmer/debugger.
2. Add exactly one source from the table. Each file defines `main()` and interrupt handlers.
3. Use optimization level **1** as recommended in the source comments. Record the actual compiler and device-pack versions with your bench results.
4. Clean and build. Resolve device/configuration-bit compatibility against your installed target support, without silently changing the original archived sources.
5. Program and verify on the actual assembled board. Record display/touch bring-up before attempting electrical measurements.

For the integrated meter source, enter the measured R11 resistance into `RS_OHMS` in a working copy. Review `DIFF_GAIN`, display orientation, touch orientation, and phase trim against the assembled hardware. Do not interpret source constants as measured calibration results.

## Pin mapping in the integrated source

| Signal | MCU port / package pin |
| --- | --- |
| LCD reset | RA0 / 2 |
| LCD data-command | RB5 / 14 |
| LCD clock | RB7 (RP7 / SCK1) / 16 |
| LCD MOSI | RB10 (RP10 / SDO1) / 21 |
| LCD backlight | RB11 (RP11 / OC2) / 22 |
| LCD chip-select | RB12 / 23 |
| Touch interrupt | RB4 / 11 |
| Touch reset | RA4 / 12 |
| Touch SCL / SDA | RB8 / 17; RB9 / 18 |
| Sine PWM | RB6 (RP6 / OC1) / 15 |
| V_BIAS | RB13 (AN11) / 24 |
| V_I | RB14 (AN10) / 25 |
| V_DUT | RB15 (AN9) / 26 |

## Intended controls and compensation

Tap switches series/parallel models. Hold for two seconds with shorted leads for short calibration; hold with open leads for open calibration. Integrated-source compensation uses `Zc = Zm - Zs`, `Yo = 1/(Zo-Zs)`, and `Zdut = Zc/(1-Zc*Yo)`. Flash persistence is enabled by `SAVE_CAL_TO_FLASH = 1`; verify actual persistence and link-map placement on hardware.

Compilation, interrupt timing, flash writes, accuracy and measurement range have not been independently validated here. Preserve known-component measurements and test conditions as evidence before documenting performance.
