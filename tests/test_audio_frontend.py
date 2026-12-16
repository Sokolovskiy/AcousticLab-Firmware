"""Validate real ESP32 output against frozen Stage 8 device and TensorFlow arrays."""
import io
import json
from pathlib import Path
import unittest
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
STAGE8 = ROOT.parent / 'AcousticLab/research/esp32s3_stage8_20261215'
CAPTURE = ROOT / 'out/stage16/device/capture.uart'


def decode(raw):
    start = raw.find(b'READY stage16')
    if start < 0:
        raise ValueError('Missing READY')
    stream = io.BytesIO(raw[start:])
    arrays, times, memory, init = {}, {}, [], []
    done = False
    for line in stream:
        words = line.strip().split()
        if not words:
            continue
        if words[0] == b'ARRAY':
            index, count = map(int, words[1:])
            if index in arrays or index not in range(18) or count != 96*64*4:
                raise ValueError('Duplicate/invalid array')
            payload = stream.read(count)
            if len(payload) != count:
                raise ValueError('Truncated array')
            values = np.frombuffer(payload, dtype='<f4').copy().reshape(96,64)
            if not np.isfinite(values).all():
                raise ValueError('Nonfinite output')
            arrays[index] = values
        elif words[0] == b'TIME':
            cycle, index, run, elapsed = map(int, words[1:])
            key = cycle, index, run
            if key in times or cycle not in range(3) or index not in range(18) or run not in range(10) or elapsed <= 0:
                raise ValueError('Duplicate/invalid timing')
            times[key] = elapsed
        elif words[0] == b'MEM':
            memory.append([words[1].decode(), *map(int,words[2:])])
        elif words[0] == b'INIT':
            init.append(int(words[1]))
        elif words[:2] == [b'PASS', b'stage16']:
            done = True
            break  # ESP-IDF may log task completion after the protocol ends.
        elif words[0] != b'READY':
            raise ValueError(f'Unexpected record: {line[:160]!r}')
    if not done or len(arrays) != 18 or len(times) != 540 or len(init) != 3 or len(memory) != 10:
        raise ValueError('Incomplete run')
    return arrays, times, memory, init


def metrics(expected, actual):
    delta = actual.astype(np.float64) - expected.astype(np.float64)
    return dict(mae=float(np.mean(np.abs(delta))), rmse=float(np.sqrt(np.mean(delta**2))),
                max_abs=float(np.max(np.abs(delta))), bit_exact=actual.tobytes()==expected.tobytes())


class FrontendTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = CAPTURE.read_bytes()
        cls.arrays, cls.times, cls.memory, cls.init = decode(cls.raw)

    def test_synthetic_stage8_regression(self):
        comparisons = {}
        for index, actual in self.arrays.items():
            old = np.load(STAGE8/'prepared'/f'{index:02d}-device.npz')['logmel']
            reference = np.load(STAGE8/'prepared'/f'{index:02d}-reference.npz')['logmel']
            # Preserve the proven Stage 8 implementation within a few FP32 ULP.
            np.testing.assert_allclose(actual, old, rtol=0, atol=2e-6)
            comparisons[str(index)] = {'stage8_device': metrics(old,actual), 'stage8_tensorflow': metrics(reference,actual)}
        expected = np.stack([np.load(STAGE8/'prepared'/f'{i:02d}-reference.npz')['logmel'] for i in range(18)])
        actual = np.stack([self.arrays[i] for i in range(18)])
        times = list(self.times.values())
        summary = dict(comparison=comparisons, pooled_tensorflow=metrics(expected,actual),
            timing_us=dict(n=len(times), median=float(np.median(times)), p95=float(np.percentile(times,95)), maximum=max(times)),
            memory_records=self.memory, init_us=self.init)
        (CAPTURE.parent/'summary.json').write_text(json.dumps(summary,indent=2,allow_nan=False)+'\n')

    def test_silence(self):
        np.testing.assert_allclose(self.arrays[0], np.log(np.float32(.001)), rtol=0, atol=1e-6)

    def test_lifecycle_no_leak(self):
        baseline = self.memory[0]
        for record in self.memory:
            if record[0] == 'released':
                self.assertEqual(record[1:3],baseline[1:3])

    def test_restore(self):
        state = json.loads((CAPTURE.parent/'state.json').read_text())
        self.assertTrue(state['restored'])
        self.assertEqual(state['before_sha256'],state['after_sha256'])

    def test_decoder_rejects_corruption(self):
        with self.assertRaises(ValueError): decode(self.raw[:self.raw.index(b'ARRAY')+100])
        start = self.raw.index(b'TIME ')
        end = self.raw.index(b'\n',start)+1
        with self.assertRaises(ValueError): decode(self.raw[:end]+self.raw[start:end]+self.raw[end:])
        start = self.raw.index(b'ARRAY ')
        end = self.raw.index(b'\n',start)+1
        bad = self.raw[:end]+np.full(96*64,np.nan,dtype='<f4').tobytes()+self.raw[end+96*64*4:]
        with self.assertRaises(ValueError): decode(bad)

if __name__ == '__main__': unittest.main()
