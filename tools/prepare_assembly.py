"""Assemble the supplied meshes and describe a round LCD for the website."""
import base64
import hashlib
import json
import struct
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NS = {'m': 'http://schemas.microsoft.com/3dmanufacturing/core/2015/02'}
SOURCE = ROOT / 'enclosure/LCR_v3_all_parts_project.3mf'
with zipfile.ZipFile(SOURCE) as archive:
    model = ET.fromstring(archive.read('3D/3dmodel.model'))
    config = ET.fromstring(archive.read('Metadata/Slic3r_PE_model.config'))
assert model.get('unit') == 'millimeter'
names = {o.get('id'): o.find("metadata[@key='name']").get('value') for o in config.findall('object')}
meshes = {}
for obj in model.findall('m:resources/m:object', NS):
    vertices = [[float(v.get(a)) for a in 'xyz'] for v in obj.findall('m:mesh/m:vertices/m:vertex', NS)]
    triangles = [[int(t.get(a)) for a in ('v1', 'v2', 'v3')] for t in obj.findall('m:mesh/m:triangles/m:triangle', NS)]
    meshes[names[obj.get('id')]] = [coordinate for t in triangles for i in t for coordinate in vertices[i]]

def bounds(values):
    return [[min(values[i::3]), max(values[i::3])] for i in range(3)]

def pack(values):
    return base64.b64encode(struct.pack('<%df' % len(values), *values)).decode()

# Keep all three source parts in their separate print positions for inspection.
part_colors = {'base': [0.16, 0.40, 0.35], 'lid': [0.32, 0.43, 0.46], 'retainer': [0.69, 0.42, 0.21]}
print_parts = [dict(name=name.title(), positions=pack(values), bounds=bounds(values),
                    color=part_colors[name], triangles=len(values)//9)
               for name, values in meshes.items()]
print_values = [v for values in meshes.values() for v in values]
(ROOT / 'site/assets/parts-data.json').write_text(json.dumps(
    dict(parts=print_parts, bounds=bounds(print_values), units='mm'), separators=(',', ':')))

base_box = bounds(meshes['base'])
base_center = [(lo + hi) / 2 for lo, hi in base_box[:2]]
base_height = base_box[2][1] - base_box[2][0]
lid_top = base_height + 2.0
original = json.loads((ROOT / 'site/assets/model-data.json').read_text())
lid_bytes = base64.b64decode(original['parts'][0]['positions'])
lid = list(struct.unpack('<%df' % (len(lid_bytes) // 4), lid_bytes))
lid_box = bounds(lid)
lid_center = [(lo + hi) / 2 for lo, hi in lid_box[:2]]
assert all(abs((b[1]-b[0])-(l[1]-l[0])) < 0.001 for b, l in zip(base_box[:2], lid_box[:2]))

def transform(values, cx, cy, flip=False, top=0):
    result = []
    for i in range(0, len(values), 3):
        x, y, z = values[i:i+3]
        result.extend([x-cx, -(y-cy) if flip else y-cy, top-z if flip else z])
    return result

# Lid print face becomes the outside face. The 2 mm plate seats on the base rim.
# Retainer screw centers in the source are (104, 52.3) and (152, 52.3).
parts = []
for name, values, color in [
    ('Base', transform(meshes['base'], *base_center), [0.18, 0.24, 0.26]),
    ('Lid', transform(lid, *lid_center, flip=True, top=lid_top), [0.24, 0.31, 0.33]),
    ('Retainer', transform(meshes['retainer'], 128.0, 52.3, flip=True, top=lid_top-5.5), [0.29, 0.34, 0.35]),
]:
    parts.append(dict(name=name, positions=pack(values), bounds=bounds(values), color=color, triangles=len(values)//9))
combined = [v for p in parts for v in struct.unpack('<%df' % (len(base64.b64decode(p['positions']))//4), base64.b64decode(p['positions']))]
data = dict(parts=parts, bounds=bounds(combined), lcd=dict(center=[0, 0, lid_top-0.94], radius=16.55, activeDiameter=32.512), units='mm')
(ROOT / 'site/assets/assembly-data.json').write_text(json.dumps(data, separators=(',', ':')))
sources = []
for name in ['LCR_v3_all_parts_project.3mf', 'LCR_v3_all_parts.stl', 'LCR_v3_all_parts_MK3S_PLA.gcode']:
    p = ROOT / 'enclosure' / name
    sources.append(dict(path='enclosure/'+name, sha256=hashlib.sha256(p.read_bytes()).hexdigest(), bytes=p.stat().st_size))
summary = dict(dimensions=[round(hi-lo, 3) for lo, hi in data['bounds']], baseHeight=base_height, lidTop=lid_top, parts=[{k:v for k,v in p.items() if k!='positions'} for p in parts], lcd='Round LCD appearance added for the preview; no LCD CAD was supplied.', source_files=sources)
(ROOT / 'docs/assembly-manifest.json').write_text(json.dumps(summary, indent=2))
print(json.dumps(dict(assembly_mm=summary['dimensions'], triangles=sum(p['triangles'] for p in parts))))
