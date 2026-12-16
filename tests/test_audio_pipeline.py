"""Validate device integration evidence and independent numerical references."""
import io
import json
from pathlib import Path
import re
import sys
import unittest
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'tests'))
from test_audio_frontend import decode as decode_stage16

OUT = ROOT/'out/stage17'

def decode(raw):
    start = raw.find(b'READY stage17')
    if start < 0:
        raise ValueError('Missing READY')
    arrays, memory, done = {}, [], False
    stream = io.BytesIO(raw[start:])
    for line in stream:
        if line.startswith(b'ARRAY '):
            _, index, kind, length = line.split()
            index, kind, length = int(index), int(kind), int(length)
            key = index, kind
            if key in arrays or index not in range(19) or kind not in (0, 1) or length != 24576:
                raise ValueError('Invalid array')
            payload = stream.read(length)
            if len(payload) != length:
                raise ValueError('Truncated array')
            values = np.frombuffer(payload, dtype='<f4').copy().reshape(96, 64)
            if not np.isfinite(values).all():
                raise ValueError('Nonfinite array')
            arrays[key] = values
        elif b'audio_memory:' in line:
            text = line.decode(errors='strict')
            tag = re.search(r'audio_memory: (\w+)', text)[1]
            memory.append(dict(phase=tag, **{k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', text)}))
        elif line.strip() == b'PASS stage17':
            done = True
            break
        elif any(token in line.lower() for token in (b'panic', b'abort', b'assert failed', b'error')):
            raise ValueError('Device error: '+repr(line))
    if not done or len(arrays) != 38 or [m['phase'] for m in memory] != ['baseline'] + ['active', 'stopped', 'released']*3:
        raise ValueError('Incomplete run')
    return arrays, memory

def fixture():
    text = (OUT/'stage17_fixture.h').read_text()
    return np.array([int(x) for x in re.search(r'pipeline_inputs\[\] = \{([^}]+)', text)[1].split(',')], dtype=np.int64).reshape(19,15600)

def process(pcm):
    gain, result = 4096, []
    for i in range(0, len(pcm), 16):
        block = pcm[i:i+16]
        peak = int(np.max(np.abs(block)))
        target = min(4096, 1048576*256//peak) if peak else 4096
        gain = target if target < gain else min(gain+4, target)
        result.extend(block*gain//256)
    return np.asarray(result)

def reference(pcm):
    text = (ROOT/'components/audio_frontend/coefficients.h').read_text()
    def coeff(name):
        values = re.search(r'\b'+name+r'\[[^]]*\]\s*=\s*\{([^}]+)', text)[1]
        def number(v):
            v = v.strip().removesuffix('f')
            return float.fromhex(v) if '0x' in v.lower() else float(v)
        return np.array([number(v) for v in values.split(',') if v.strip()])
    hann, offsets, bins, weights = [coeff(n) for n in ('hann','mel_offsets','mel_bins','mel_values')]
    offsets, bins = offsets.astype(int), bins.astype(int)
    frames = np.lib.stride_tricks.sliding_window_view(pcm.astype(np.float64)/8388608, 400)[::160]
    magnitude = np.abs(np.fft.rfft(frames*hann, n=512))
    mel = np.stack([np.sum(magnitude[:, bins[offsets[m]:offsets[m+1]]] * weights[offsets[m]:offsets[m+1]], axis=1) for m in range(64)], axis=1)
    return np.log(mel+.001)

class PipelineTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = (OUT/'device/capture.uart').read_bytes()
        cls.arrays, cls.memory = decode(cls.raw)

    def test_raw_frontend_regression(self):
        old, *_ = decode_stage16((ROOT/'out/stage16/device/capture.uart').read_bytes())
        for i in range(18):
            np.testing.assert_allclose(self.arrays[i,0], old[i], rtol=0, atol=2e-6)

    def test_independent_pipeline_reference(self):
        results = []
        for i, pcm in enumerate(fixture()):
            for kind, values in enumerate((pcm, process(pcm))):
                expected = reference(values)
                actual = self.arrays[i,kind].astype(np.float64)
                delta = actual - expected
                # Check linear mel+offset: log amplifies FP32 FFT roundoff at
                # spectral nulls. Frozen Stage 16 raw log-mel remains subject
                # to the separate, unchanged 2e-6 regression bound above.
                np.testing.assert_allclose(np.exp(actual), np.exp(expected), rtol=5e-5, atol=5e-5)
                results.append(dict(index=i, kind=kind, mae=float(np.mean(np.abs(delta))),
                    max_abs=float(np.max(np.abs(delta))),
                    max_linear_scaled=float(np.max(np.abs(np.exp(actual)-np.exp(expected))/(1+np.exp(expected))))))
        (OUT/'numerical.json').write_text(json.dumps(results, indent=2)+'\n')

    def test_lifecycle_memory(self):
        released = [m for m in self.memory if m['phase']=='released']
        for record in released[1:]:
            for key in ('internal','psram','largest_internal','largest_psram'):
                self.assertEqual(record[key], released[0][key])
        # Stage 15 documented a one-time I2S driver cost; report its actual value.
        (OUT/'memory.json').write_text(json.dumps(self.memory, indent=2)+'\n')

    def test_flash_restored(self):
        for name in ('device','production'):
            state = json.loads((OUT/name/'state.json').read_text())
            self.assertTrue(state['restored'])
            self.assertEqual(state['before_sha256'],state['after_sha256'])

    def test_production_sessions(self):
        released = []
        for name, expected, reason in [('ambient',19,0), ('partial',0,0), ('stop',0,1)]:
            text = (OUT/'production'/name/'device.txt').read_text()
            self.assertRegex(text, rf'Frontend patches={expected} hop=8000 crc=[0-9a-f]+ status=ESP_OK')
            self.assertRegex(text, rf'Capture complete frames=\d+ reason={reason}')
            self.assertIn('frontend_released',text)
            result = json.loads((OUT/'production'/name/'results.json').read_text())
            self.assertTrue(all(result['checks'].values()))
            line = next(line for line in text.splitlines() if 'audio_memory: released ' in line)
            released.append({key: int(value) for key,value in re.findall(r'(\w+)=(\d+)', line)})
        for record in released[1:]:
            for key in ('internal','psram','largest_internal','largest_psram'):
                self.assertEqual(record[key], released[0][key])

    def test_decoder_rejects_corruption(self):
        start = self.raw.index(b'ARRAY ')
        end = self.raw.index(b'\n',start)+1
        for data in (self.raw[:end+100], self.raw.replace(b'PASS stage17', b'FAIL stage17'),
                     self.raw[:end]+np.full(6144,np.nan,dtype='<f4').tobytes()+self.raw[end+24576:]):
            with self.assertRaises(ValueError): decode(data)

if __name__ == '__main__': unittest.main()
