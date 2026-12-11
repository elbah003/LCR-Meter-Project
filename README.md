# LCR Meter

**EE3951W Junior Design Project**

[Live website](https://elbah003.github.io/LCR-Meter-Project/) · [Website setup](docs/publication.md)

A compact meter for resistance, inductance, and capacitance, built with a custom circuit, a PIC24 microcontroller, and a round touch display.

## Team

Ishaan Mehta · Ishaan Goyal · Mohamed Elbahrawy · Pops Anim

## Hardware

- PIC24FJ64GA002 microcontroller
- 1.28-inch, 240 × 240 round touch LCD
- 1 kHz test signal
- Touch controls for series/parallel mode and open/short calibration

## Project files

| Location | Contents |
| --- | --- |
| `firmware/test/main.c` | Test program, originally `main.c` |
| `firmware/lcd-meter/main.c` | LCD and meter program, originally `main (1).c` |
| `enclosure/` | Full enclosure project, STL models, and MK3S PLA print files |
| `site/` | Website and interactive 3D viewers |
| `docs/` | [Firmware setup](docs/firmware.md) and [enclosure details](docs/enclosure.md) |

## 3D model

The website shows the assembled enclosure with an LCD preview. Drag to rotate and scroll to zoom. Outside dimensions: **60.84 × 75.23 × 37.64 mm**.

The updated press-fit lid mounts the LCD directly, without a separate retainer. The part viewer shows the base and current lid.

[Current lid STL](enclosure/LCR_v3_cover_pressfit.stl) · [MK3S PLA print file](enclosure/LCR_v3_cover_pressfit_0.3mm_PLA_MK3S_31m.gcode)

## Measurement results

| Component | Nominal | Meter | Deviation |
| --- | --- | --- | --- |
| Resistor | 100 Ω | 98.94 Ω | 1.06% |
| Capacitor | 100 nF | 105.3 nF | 5.30% |
| Inductor | 100 mH | 101.4 mH | 1.40% |

1 kHz, series mode, open-only calibration. Deviations are relative to nominal component values. [Measurement photos](site/assets/images/).

## Run the website locally

```sh
python3 tools/prepare_assets.py
python3 tools/build_site.py
python3 -m http.server 8000 --directory site/dist
```

Open `http://localhost:8000` in Chrome. Updates pushed to `main` publish automatically to GitHub Pages.

## Build the firmware

Use MPLAB X and XC16 for PIC24FJ64GA002. Build one `main.c` version at a time. See [firmware setup](docs/firmware.md) for connections and calibration.
