"""Prepare the approved frozen Stage 4 standard YAMNet W16A16 fixtures."""
import hashlib
import json
from pathlib import Path
import shutil

root = Path(__file__).resolve().parents[1]
source = root.parent / 'AcousticLab/research/esp32s3_stage4_20261215'
target = root / 'out/stage22/fixtures'
reference = json.loads((root / 'tests/espdl_full/reference.json').read_text())
# Verify provenance before copying only the two approved binary assets.
for name, digest in reference['source_files_sha256'].items():
    if hashlib.sha256((source / name).read_bytes()).hexdigest() != digest:
        raise RuntimeError(f'Historical evidence mismatch: {name}')
desktop = json.loads((source / 'references/espdl-w16a16.json').read_text())
assert desktop['expected'] == reference['desktop_expected']
assert all(desktop[key] == reference[key] for key in
           ['model_sha256', 'inputs_sha256', 'input_scale', 'output_scale'])
for boot in range(1, 4):
    events = [json.loads(line[6:]) for line in
              (source / f'runs/espdl-w16a16/device-{boot:02}.txt').read_text().splitlines()
              if line.startswith('BENCH ')]
    calls = [event for event in events if event['event'] == 'invoke']
    assert len(calls) == 40
    assert {(e['sample'], e['repeat']) for e in calls} == {(s, r) for s in range(8) for r in range(5)}
    assert all(e['refilled'] and e['output'] == reference['expected'][e['sample']] for e in calls)
assets = {'model.data': reference['model_sha256'], 'inputs.bin': reference['inputs_sha256']}
for name, digest in assets.items():
    path = source / 'prepared/espdl-w16a16' / name
    if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
        raise RuntimeError(f'Stage 4 artifact mismatch: {path}')
target.mkdir(parents=True, exist_ok=True)
for name in assets:
    shutil.copyfile(source / 'prepared/espdl-w16a16' / name, target / name)
header = '#pragma once\n#include <stdint.h>\n'
for key in ['expected', 'desktop_expected']:
    rows = ',\n'.join('{' + ','.join(map(str, row)) + '}' for row in reference[key])
    header += f'static const int16_t {key}[8][521] = {{\n{rows}\n}};\n'
(target / 'fixture.h').write_text(header)
(target / 'manifest.json').write_text(json.dumps({
    'source_commit': reference['source_commit'], 'source': str(source),
    'sha256': assets, 'historical_sources': reference['source_files_sha256']}, indent=2) + '\n')
print('Stage 4 standard YAMNet W16A16 frozen assets verified; no quantization performed')
