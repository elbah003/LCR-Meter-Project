"""Generate a static site and self-contained 3D viewer from local, inspected assets."""
from pathlib import Path
import json
import shutil
import argparse
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[1]
SITE=ROOT/'site'
DIST=SITE/'dist'
DIST.mkdir(exist_ok=True)
subprocess.run([sys.executable, str(ROOT/'tools/prepare_assembly.py')], check=True)
data=(SITE/'assets/model-data.json').read_text()
engine=(SITE/'viewer.js').read_text()
shell=(SITE/'viewer-shell.html').read_text()
fragment=shell+'\n<script>\n'+engine+'\nmountLCRViewer(document.getElementById("lcr-inspector"),'+data+');\n</script>\n'
args=argparse.ArgumentParser()
args.add_argument('--inline-output',type=Path,default=SITE/'inspector-fragment.html')
viz=args.parse_args().inline_output
assert len(fragment.encode())<1048576
viz.write_text(fragment)
viewer='''<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>LCR lid and retainer | 3D inspector</title><style>
:root{--background:#eef2f3;--foreground:#162e38;--primary:#277465;--blue:#d1773c;--viz-series-1:#b16b35;font:16px system-ui;color:var(--foreground);background:var(--background)}*{box-sizing:border-box}body{margin:0;padding:20px}.viz-controls{display:flex;flex-wrap:wrap;gap:8px;align-items:center}.form-label{display:block}.form-select,.btn{font:inherit;color:inherit;background:transparent;border:1px solid #9aaeb4;border-radius:6px;padding:9px 12px}.btn{cursor:pointer}.form-select{margin-left:6px}.form-range{display:block;width:100%;accent-color:var(--primary)}.text-small{font-size:14px;line-height:1.6}[hidden]{display:none!important}canvas{cursor:grab}canvas:active{cursor:grabbing}button:focus-visible,select:focus-visible,input:focus-visible{outline:3px solid #d1773c;outline-offset:3px}@media(prefers-color-scheme:dark){:root{--background:#122029;--foreground:#e4edef;--primary:#327b6d;--blue:#e3a05f;--viz-series-1:#e3a05f}.btn,.form-select{border-color:#667f88}.form-select option{background:#122029}}
</style><body>'''+fragment+'''<p class="text-small">Drag to orbit · scroll to zoom · STL geometry, interpreted in millimeters. G-code is visualized only; no printer connection.</p></body></html>'''
(DIST/'viewer.html').write_text(viewer)
assembly_data=(SITE/'assets/assembly-data.json').read_text()
assembly_engine=(SITE/'assembly-viewer.js').read_text()
assembly_shell=(SITE/'assembly-shell.html').read_text()
assembly='''<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>LCR Meter | Assembled 3D model</title><style>
:root{font:16px system-ui,sans-serif;color:#18333a;color-scheme:light}*{box-sizing:border-box}html,body{height:100%;margin:0}body{padding:16px;background:radial-gradient(ellipse at 50% 42%,#f6faf9,#e1eae9)}#assembly-viewer{height:100%;display:flex;flex-direction:column;gap:12px}.controls{display:flex;gap:8px;flex-wrap:wrap;flex-shrink:0}button{font:inherit;color:inherit;background:#ffffffb8;border:1px solid #abbcbb;border-radius:6px;padding:9px 12px;min-height:42px;cursor:pointer}button:hover{background:#fff}button:focus-visible,canvas:focus-visible{outline:3px solid #26735d;outline-offset:2px}canvas{display:block;touch-action:none;cursor:grab;flex-shrink:0}canvas:active{cursor:grabbing}.hint{font-size:14px;line-height:1.5;min-height:21px;margin:0;flex-shrink:0;color:#486466}@media(max-width:400px){button{padding:8px 10px;font-size:14px}}
</style></head><body>'''+assembly_shell+'<script>'+assembly_engine+'\nmountAssemblyViewer(document.getElementById("assembly-viewer"),'+assembly_data+');</script></body></html>'
(DIST/'assembly-viewer.html').write_text(assembly)
(DIST/'hero-viewer.html').write_text(assembly)

for name,folder in [('test-main.c','firmware/test/main.c'),('lcd-meter-main.c','firmware/lcd-meter/main.c'),('LCR_v4_lid_and_retainer.stl','enclosure/LCR_v4_lid_and_retainer.stl'),('LCR_v4_lid_and_retainer_MK3S_PLA.gcode','enclosure/LCR_v4_lid_and_retainer_MK3S_PLA.gcode')]:
    d=DIST/'downloads'/name;d.parent.mkdir(exist_ok=True);shutil.copyfile(ROOT/folder,d)
shutil.copyfile(ROOT/'docs/artifact-manifest.json',DIST/'downloads/artifact-manifest.json')
for name in ['LCR_v3_all_parts_project.3mf','LCR_v3_all_parts.stl','LCR_v3_all_parts_MK3S_PLA.gcode']:
    shutil.copyfile(ROOT/'enclosure'/name,DIST/'downloads'/name)
shutil.copyfile(SITE/'index.html',DIST/'index.html')
shutil.copyfile(SITE/'style.css',DIST/'style.css')
if (SITE/'assets/images').exists():
    shutil.copytree(SITE/'assets/images',DIST/'assets/images',dirs_exist_ok=True)
print(json.dumps(dict(inline_bytes=len(fragment.encode()),website=str(DIST),viewer=str(DIST/'viewer.html'))))
