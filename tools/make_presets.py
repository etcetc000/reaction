#!/usr/bin/env python3
"""Write presets/<name>.json from definition.json's named presets.

Usage: python tools/make_presets.py <a build's content/presets/reaction/default.json>
The build's generated init preset is the template (version 4, presetDefaults envelope);
only the declared engine params change.
"""
import json
import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent
template = json.loads(Path(sys.argv[1]).read_text())
definition = json.loads((root / 'definition.json').read_text())
order = [p['id'] for p in definition['parameters']]
assert template['type'] == definition['id'] and template['version'] == 4 and not template['regions']

out = root / 'presets'
out.mkdir(exist_ok=True)
for name, values in definition['presets'].items():
    slug = re.sub(r'[^a-z0-9]+', '-', name.lower()).strip('-')
    assert re.fullmatch(r'[a-z0-9_-]{1,24}', slug), slug
    preset = json.loads(json.dumps(template))
    params = preset['engine']['params']
    params[:len(order)] = [min(32767, round(values[i] * 32767)) for i in order]
    params[len(order):] = [0] * (len(params) - len(order))  # undeclared words read zero
    (out / f'{slug}.json').write_text(json.dumps(preset, indent=2) + '\n')
    print(slug, preset['engine']['params'])
