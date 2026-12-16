"""Reuse local Stage 15/16 controls; never access the research repository."""
import hashlib
import json
from pathlib import Path
import re
import struct
import wave

ROOT = Path(__file__).resolve().parents[1]
out = ROOT / 'out/stage17'
out.mkdir(parents=True, exist_ok=True)
fixture = ROOT / 'out/stage16/stage16_fixture.h'
wav = ROOT / 'out/stage15/final-ambient-10s/raw.wav'
text = fixture.read_text()
pcm = [int(x) * 256 for x in re.search(r'pcm_inputs[^=]*=\s*\{([^}]+)', text)[1].split(',')]
assert len(pcm) == 18 * 15600
assert hashlib.sha256(wav.read_bytes()).hexdigest() == '27e1fb5d9ae8344268efab214c14a56b972550bbe3d7b956e99def0197f13a53'
with wave.open(str(wav)) as w:
    assert (w.getnchannels(), w.getsampwidth(), w.getframerate()) == (1, 3, 16000)
    data = w.readframes(15600)
pcm += [int.from_bytes(data[i:i+3], 'little', signed=True) for i in range(0, len(data), 3)]

def process(values):
    gain, output = 4096, []
    for start in range(0, len(values), 16):
        block = values[start:start+16]
        peak = max(map(abs, block))
        target = min(4096, 1048576*256//peak) if peak else 4096
        gain = target if target < gain else min(gain+4, target)
        output.extend(x*gain//256 for x in block)
    return output

import zlib
crcs = []
for index in range(19):
    result = process(pcm[index*15600:(index+1)*15600])
    crcs.append(zlib.crc32(struct.pack('<15600i', *result)))
(out/'stage17_fixture.h').write_text('#include <stdint.h>\n#define INPUT_COUNT 19\n'
    + 'static const int32_t pipeline_inputs[] = {' + ','.join(map(str, pcm)) + '};\n'
    + 'static const uint32_t processed_crc[] = {' + ','.join(str(x)+'U' for x in crcs) + '};\n')
(out/'provenance.json').write_text(json.dumps({str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest()
    for p in (fixture, wav, ROOT/'out/stage16/device/capture.uart')}, indent=2)+'\n')
print('PASS: 18 local Stage 16 controls + exact Stage 15 PCM24 recording patch; 19 oracle CRCs')
