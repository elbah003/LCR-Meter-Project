"""Read supplied STL and G-code without executing printer commands. Standard library only."""
import base64
import hashlib
import json
import math
import re
import shutil
import struct
import argparse
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser()
parser.add_argument('--source', type=Path, help='Optional directory containing the four originally supplied files')
SOURCE=parser.parse_args().source
FILES = {
    'main.c': 'firmware/test/main.c',
    'main (1).c': 'firmware/lcd-meter/main.c',
    'LCR_v4_lid_and_retainer.stl': 'enclosure/LCR_v4_lid_and_retainer.stl',
    'LCR_v4_lid_and_retainer_MK3S_PLA.gcode': 'enclosure/LCR_v4_lid_and_retainer_MK3S_PLA.gcode',
}
provenance = []
for name, dest in FILES.items():
    target = ROOT / dest
    target.parent.mkdir(parents=True, exist_ok=True)
    if SOURCE is not None:
        shutil.copyfile(SOURCE / name, target)
    assert target.exists(), f'Missing {target}; import original files using --source DIRECTORY'
    provenance.append(dict(original_name=name, repository_path=dest, sha256=hashlib.sha256(target.read_bytes()).hexdigest(), size_bytes=target.stat().st_size))

b = (ROOT / FILES['LCR_v4_lid_and_retainer.stl']).read_bytes()
n = struct.unpack_from('<I', b, 80)[0]
assert len(b) == 84 + n * 50, 'Expected a binary STL'
triangles = [list(struct.unpack_from('<9f', b, 84 + i * 50 + 12)) for i in range(n)]
parent = list(range(n))
def find(i):
    while i != parent[i]:
        parent[i] = parent[parent[i]]
        i = parent[i]
    return i
vertices = {}
for i, tri in enumerate(triangles):
    assert all(math.isfinite(v) for v in tri)
    for j in (0, 3, 6):
        k = tuple(round(v, 5) for v in tri[j:j+3])
        if k in vertices:
            parent[find(i)] = find(vertices[k])
        vertices[k] = i
groups = {}
for i, tri in enumerate(triangles):
    groups.setdefault(find(i), []).extend(tri)
groups = sorted(groups.values(), key=len, reverse=True)
def bounds(values, stride=3):
    return [[min(values[i::stride]), max(values[i::stride])] for i in range(3)]
parts = []
for i, v in enumerate(groups):
    box = bounds(v)
    parts.append(dict(name='Part ' + str(i+1), triangles=len(v)//9, bounds=box, size=[round(hi-lo, 3) for lo, hi in box], positions=base64.b64encode(struct.pack('<%df' % len(v), *v)).decode()))

text = (ROOT / FILES['LCR_v4_lid_and_retainer_MK3S_PLA.gcode']).read_text()
pos = dict(X=0., Y=0., Z=0., E=0.)
absolute = True
relative_e = True
layer = -1
segments = []
layers = []
unsupported = set()
for raw in text.splitlines():
    if raw.startswith(';LAYER_CHANGE'):
        layer += 1
    line = raw.split(';')[0].strip()
    if not line:
        continue
    command = line.split()[0]
    vals = {k: float(v) for k, v in re.findall(r'([XYZE])\s*(-?(?:\d+(?:\.\d*)?|\.\d+))', line)}
    if command == 'G90': absolute = True
    elif command == 'G91': absolute = False
    elif command == 'M82': relative_e = False
    elif command == 'M83': relative_e = True
    elif command == 'G92': pos.update(vals)
    elif command in ('G2', 'G3'): unsupported.add(command)
    elif command in ('G0', 'G1'):
        new = dict(pos)
        for k in 'XYZ':
            if k in vals: new[k] = vals[k] if absolute else pos[k] + vals[k]
        de = vals.get('E', 0) if relative_e else vals.get('E', pos['E']) - pos['E']
        if 'E' in vals: new['E'] = pos['E'] + vals['E'] if relative_e else vals['E']
        if layer >= 0 and de > 0 and math.dist([new[k] for k in 'XYZ'], [pos[k] for k in 'XYZ']) > 0.001:
            segments.extend([pos[k] for k in 'XYZ'] + [new[k] for k in 'XYZ'])
            while len(layers) <= layer: layers.append(dict(z=round(new['Z'], 3), end=0))
            layers[layer]['end'] = len(segments)//6
        pos = new
for i in range(1, len(layers)):
    if layers[i]['end'] == 0: layers[i]['end'] = layers[i-1]['end']
settings = {}
for key in ['printer_model', 'filament_type', 'nozzle_diameter', 'layer_height', 'first_layer_height', 'fill_density', 'perimeters', 'bed_temperature', 'temperature']:
    m = re.search(r'^; ' + key + r' = (.+)$', text, re.M)
    if m: settings[key] = m.group(1)
time = re.search(r'^; estimated printing time \(normal mode\) = (.+)$', text, re.M)
if time: settings['estimated_time'] = time.group(1)
model_bounds = bounds([c for t in triangles for c in t])
data = dict(parts=parts, bounds=model_bounds, units='mm (interpreted from slicer profile; STL itself is unitless)', gcode=dict(positions=base64.b64encode(struct.pack('<%df' % len(segments), *segments)).decode(), layers=layers, bounds=bounds(segments), segments=len(segments)//6, settings=settings, unsupported=sorted(unsupported)))
(ROOT/'site/assets/model-data.json').write_text(json.dumps(data, separators=(',', ':')))
summary = dict(stl=dict(triangles=n, components=[{k:v for k,v in p.items() if k != 'positions'} for p in parts], bounds=model_bounds), gcode={k:v for k,v in data['gcode'].items() if k not in ['positions','layers']}, layer_count=len(layers), source_files=provenance)
(ROOT/'docs/artifact-manifest.json').write_text(json.dumps(summary, indent=2))
print(json.dumps(summary, indent=2))
