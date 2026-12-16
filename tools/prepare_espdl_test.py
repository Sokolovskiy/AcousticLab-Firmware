"""Copy only the approved frozen Stage 3 W16A16 model and eight inputs."""
import hashlib
import json
from pathlib import Path
import shutil

root = Path(__file__).resolve().parents[1]
source = root.parent / 'AcousticLab/research/esp32s3_stage3_20261214'
target = root / 'out/stage21/fixtures'
reference = json.loads((root / 'tests/espdl/reference.json').read_text())
assets = {'model.data': reference['model_sha256'], 'inputs.bin': reference['inputs_sha256']}
for name, digest in assets.items():
    path = source / 'prepared/espdl-w16a16' / name
    if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
        raise RuntimeError(f'Stage 3 artifact mismatch: {path}')
target.mkdir(parents=True, exist_ok=True)
for name in assets:
    shutil.copyfile(source / 'prepared/espdl-w16a16' / name, target / name)
expected = ',\n'.join('{' + ','.join(map(str, row)) + '}' for row in reference['expected'])
(target / 'fixture.h').write_text(
    '#pragma once\n#include <stdint.h>\nstatic const int16_t expected[8][4] = {\n' + expected + '\n};\n')
(target / 'manifest.json').write_text(json.dumps({
    'source_commit': '9300c03599919457a8e04abeb361858b37f390c7',
    'source': str(source), 'sha256': assets}, indent=2) + '\n')
print('Stage 3 frozen assets verified and prepared; no quantization performed')
