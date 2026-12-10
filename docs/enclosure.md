# Supplied enclosure artifacts

Revision 4 upload: `LCR_v4_lid_and_retainer.stl` and its MK3S PLA G-code. The STL has 2,924 triangles in two disconnected mesh components. Component names in the viewer follow the supplied filename: the larger part is the lid, the smaller part is the retainer. This is not an assembly reconstruction.

| Part | X × Y × Z envelope, interpreted as mm |
| --- | --- |
| Lid | 60.840 × 75.230 × 5.500 |
| Retainer | 55.000 × 38.535 × 1.600 |

The print arrangement's overall 125 × 75.23 × 5.5 envelope includes the spacing between parts. Do not use it as the assembled case dimensions. The separate base, assembled case height, fastening details, tolerances and LCD fit cannot be established from this upload alone.

## G-code metadata

PrusaSlicer 2.7.2; MK3S; PLA; 0.4 mm nozzle; first and subsequent layer heights 0.2 mm; 27 layers; 20% infill; two perimeters; 215 °C nozzle and 60 °C bed; estimated normal print time 50m 59s and filament mass 10.29 g. These are slicer settings/estimates, not measured production results.

The G-code includes machine-specific startup and shutdown commands. The viewer never executes them. Re-slice the STL for a different printer or profile. G-code boundaries include skirt/perimeter extrusion and differ from the nominal mesh envelope. The final deposited layer is Z=5.4 mm while the STL maximum is 5.5 mm, as recorded by these supplied artifacts.

The artifact manifest contains the exact original hashes and measured mesh bounds. The Python converter reads binary STL and this file's linear extrusion moves. It rejects/flags unsupported arc commands in its metadata rather than claiming to render them accurately.
