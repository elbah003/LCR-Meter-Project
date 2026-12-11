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

A separate part viewer shows the enclosure base, lid, and retainer. The full enclosure and revision 4 lid files are available to download.

## Run the website locally

```sh
python3 tools/prepare_assets.py
python3 tools/build_site.py
python3 -m http.server 8000 --directory site/dist
```

Open `http://localhost:8000` in Chrome. Updates pushed to `main` publish automatically to GitHub Pages.

## Build the firmware

Use MPLAB X and XC16 for PIC24FJ64GA002. Build one `main.c` version at a time. See [firmware setup](docs/firmware.md) for connections and calibration.
