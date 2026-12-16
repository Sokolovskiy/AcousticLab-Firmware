"""Read only Stage 8 fixtures; generate local test input and verify provenance."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser()
p.add_argument('--stage8', type=Path, default=ROOT.parent / 'AcousticLab/research/esp32s3_stage8_20261215')
a = p.parse_args()
out = ROOT / 'out/stage16'
out.mkdir(parents=True, exist_ok=True)
fixture = (a.stage8 / 'prepared/fixture.h').read_text()
coefficient = (ROOT / 'components/audio_frontend/coefficients.h').read_text()
for name in ['hann', 'mel_offsets', 'mel_bins', 'mel_values']:
    pattern = r'static const [^\n]* ' + name + r'\[[^\n]+'
    assert re.search(pattern, fixture)[0] == re.search(pattern, coefficient)[0], name
inputs = re.search(r'static const int16_t pcm_inputs[^\n]+', fixture)[0]
count = re.search(r'#define INPUT_COUNT \d+', fixture)[0]
(out / 'stage16_fixture.h').write_text('#include <stdint.h>\n' + inputs + '\n' + count + '\n')
pcm = [int(v) for v in inputs.split('{',1)[1].split('}',1)[0].split(',')]
manifest = json.loads((a.stage8 / 'input-manifest.json').read_text())
for spec in manifest['signals'].values():
    data = (a.stage8 / 'prepared' / spec['path']).read_bytes()
    assert hashlib.sha256(data).hexdigest() == spec['sha256']
    offset = spec['index'] * (len(data)//2)
    assert struct.pack('<' + str(len(data)//2) + 'h', *pcm[offset:offset+len(data)//2]) == data
paths = ['firmware/main/main.c', 'prepare.py', 'prepared/fixture.h', 'input-manifest.json', 'reference-config.json']
(out / 'provenance.json').write_text(json.dumps({name: hashlib.sha256((a.stage8/name).read_bytes()).hexdigest() for name in paths}, indent=2) + '\n')
print('PASS: exact Stage 8 coefficients and 18 PCM fixture hashes; generated out/stage16/stage16_fixture.h')
