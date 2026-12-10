# LCR Meter

[Project repository](https://github.com/elbah003/LCR-Meter-Project) · [Website setup](docs/publication.md)

We are **Ishaan Mehta, Ishaan Goyal, and Mohamed Elbahrawy**. We built a PIC24-based LCR meter with a round touch LCD and a custom printed enclosure for our **EE3951W Junior Design Project**.

We bring our analog hardware, embedded measurement firmware, display, and mechanical design together in this project. Our website tells the story of the complete instrument and includes an illustrative assembled-meter render. We also provide an interactive viewer of our actual STL and G-code extrusion layers. We preserve our supplied firmware and print artifacts byte-for-byte.

## Project contents

| Location | Purpose |
| --- | --- |
| `firmware/test/main.c` | Original `main.c`; defaults to display/touch bring-up through `APP_LCD_TEST` |
| `firmware/lcd-meter/main.c` | Original `main (1).c`; integrated LCD, touch, measurement, and calibration firmware |
| `enclosure/` | Original revision 4 lid/retainer STL and MK3S PLA G-code |
| `docs/` | Build instructions, artifact dimensions, checksums, and publication checklist |
| `site/` | Static website source and dependency-free interactive 3D viewer |
| `tools/` | Standard-library Python asset conversion and site build scripts |

## Hardware and measurement approach

- MCU: PIC24FJ64GA002, configured for an 8 MHz primary crystal with PLL and a 16 MHz instruction clock.
- Display: Waveshare 1.28-inch round LCD, GC9A01 controller, 240 × 240 pixels, SPI.
- Touch: CST816S, I2C address `0x15`.
- Meter firmware: 1 kHz stimulus, 64 kHz PWM, alternating DUT/current ADC sampling, synchronous sine/cosine accumulation over 64 stimulus cycles.
- Impedance calculation in the supplied source: `Z = DIFF_GAIN * RS_OHMS * (V_DUT_phasor / V_I_phasor)`.
- User controls: tap for series/parallel; hold for two seconds with open or short leads to calibrate.

These are descriptions of the supplied source, not newly verified performance claims. Measurement accuracy, range, and repeatability require recorded bench results.

## Firmware

See [firmware setup](docs/firmware.md). Build **one** supplied `main.c` at a time in an MPLAB X project targeting PIC24FJ64GA002 with XC16. Do not add both versions to the same build.

The provided files do not include an MPLAB project, linker/build configuration, or programmed HEX file. Firmware compilation and on-device operation were not verified during repository preparation.

## Enclosure and 3D view

See [enclosure notes](docs/enclosure.md). The upload contains **the lid and retainer only**, in print layout. It does not contain the enclosure base or editable Fusion source.

The larger part's mesh envelope is **60.84 × 75.23 × 5.50 mm**; the smaller part's is **55.00 × 38.535 × 1.60 mm**. STL is unitless; mm is inferred from the matching slicer profile. These final supplied dimensions replace earlier provisional enclosure plans.

Print settings recorded in the G-code: Prusa MK3S, PLA, 0.4 mm nozzle, 0.20 mm layers, 20% infill, two perimeters, 215 °C nozzle and 60 °C bed. Estimated normal-mode time: 50m 59s. Re-slice for other printers/materials.

## Website and local preview

Requires Python 3. No npm installation, external 3D library, or build framework is required.

```sh
python3 tools/prepare_assets.py
python3 tools/build_site.py
python3 -m http.server 8000 --directory site/dist
```

Open `http://localhost:8000` for the showcase or `http://localhost:8000/viewer.html` for the standalone viewer. The standalone viewer also opens directly from disk and embeds all geometry. Only the showcase fonts use an optional external service; system font fallbacks are provided.

The viewer supports orbit, zoom, top/underside views, individual part selection, and G-code layer inspection. Toolpaths include positive-extrusion linear moves after the first layer marker, excluding travel, homing, and the initial purge line. It handles absolute/relative XYZ and E modes and G92 resets. It visualizes movement without sending commands to a printer.

The checked-in GitHub Pages workflow builds `site/dist`. After pushing, choose **Settings → Pages → Source: GitHub Actions** to enable it. See [publication checklist](docs/publication.md).

## Credits and licensing

Our team is **Ishaan Mehta, Ishaan Goyal, and Mohamed Elbahrawy**. We completed our firmware and enclosure work as part of this project. We prepared the website organization and artifact viewer with Codex assistance. Our assembled-meter hero image is an AI-generated product illustration based on our lid geometry; its base, socket detail, and example display reading are illustrative, not an exact reconstruction of complete CAD or a measured result. We preserve the original firmware and print files unchanged. We have not selected a redistribution license; we will agree on one as a team before adding it.

## Validation status

Original input hashes and geometry/toolpath metadata are recorded in [artifact-manifest.json](docs/artifact-manifest.json). Asset conversion, JavaScript syntax, local link targets, and viewer event handlers can be checked locally. No browser-rendered QA, firmware compilation, print execution, physical fit check, or electrical accuracy test is implied.
