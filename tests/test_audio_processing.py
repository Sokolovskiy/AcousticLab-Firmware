"""Compile and test the actual portable C component, without ESP32 access."""
import ctypes as C
import math
import os
from pathlib import Path
import random
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'out' / 'stage15-tests'
OUT.mkdir(parents=True, exist_ok=True)
CC = os.environ.get('AUDIO_TEST_CC', 'gcc')
subprocess.run([CC, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-shared',
                '-I' + str(ROOT / 'components/audio_processing/include'),
                '-I' + str(ROOT / 'components/audio_capture/include'),
                str(ROOT / 'components/audio_processing/audio_processing.c'),
                str(ROOT / 'tests/pcm_decode.c'), '-o', str(OUT / 'processing.dll')], check=True)
LIB = C.CDLL(str(OUT / 'processing.dll'))


class State(C.Structure):
    _fields_ = [('gain', C.c_uint32)]


class Stats(C.Structure):
    _fields_ = [(name, C.c_uint64) for name in ('samples', 'active', 'clipped', 'gain_sum')] + [
        ('gain_min', C.c_uint32), ('gain_max', C.c_uint32)]


LIB.audio_processing_reset.argtypes = [C.POINTER(State)]
LIB.audio_processing_process.argtypes = [C.POINTER(State), C.POINTER(C.c_int32),
                                         C.POINTER(C.c_int32), C.c_size_t, C.POINTER(Stats)]
LIB.audio_processing_process.restype = C.c_bool
LIB.test_decode.argtypes = [C.c_uint32]
LIB.test_decode.restype = C.c_int32


def reference(values, gain=4096):
    result, gains = [], []
    for start in range(0, len(values), 16):
        block = values[start:start + 16]
        peak = max(abs(x) for x in block)
        target = min(4096, 1048576 * 256 // peak) if peak else 4096
        gain = target if target < gain else min(gain + 4, target)
        result.extend(max(-8388608, min(8388607, x * gain // 256)) for x in block)
        gains.extend([gain] * len(block))
    return result, gains, gain


def process(values, state=None, inplace=False):
    state = state or State(4096)
    source = (C.c_int32 * len(values))(*values)
    dest = source if inplace else (C.c_int32 * len(values))()
    stats = Stats()
    if not LIB.audio_processing_process(C.byref(state), source, dest, len(values), C.byref(stats)):
        raise ValueError('Rejected PCM')
    return list(dest), stats, state


class ProcessingTests(unittest.TestCase):
    def verify(self, values):
        expected, gains, final = reference(values)
        actual, stats, state = process(values)
        self.assertEqual(actual, expected)
        self.assertEqual(state.gain, final)
        self.assertEqual(stats.samples, len(values))
        self.assertEqual(stats.active, sum(g < 4096 for g in gains))
        self.assertEqual(stats.clipped, 0)
        self.assertEqual(stats.gain_sum, sum(gains))
        self.assertEqual(stats.gain_min, min(gains))
        self.assertEqual(stats.gain_max, max(gains))
        self.assertLessEqual(max(map(abs, actual)), 1048576)

    def test_decode_boundaries_and_unused_bits(self):
        for x in [-8388608, -8388607, -257, -256, -1, 0, 1, 255, 256, 8388607]:
            for low in range(256):
                self.assertEqual(LIB.test_decode(((x & 0xffffff) << 8) | low), x)

    def test_all_pcm16_codes(self):
        self.verify([x * 256 for x in range(-32768, 32768)])

    def test_silence(self):
        self.verify([0] * 16000)

    def test_quiet_dc_and_negative_floor(self):
        self.verify([123, -123, 1, -1] * 31 + [-8388608] + [-1] * 38)

    def test_sine(self):
        self.verify([int(8000000 * math.sin(2 * math.pi * 1000 * i / 16000)) for i in range(16001)])

    def test_attack_and_release(self):
        values = [0] * 16 + [8388607] + [-1] * 15 + [0] * 16384
        self.verify(values)
        output, stats, state = process(values)
        self.assertEqual(output[16], 1048575)
        self.assertEqual(state.gain, 4096)
        self.assertGreater(stats.active, 1000)

    def test_random_partial_block(self):
        rng = random.Random(15)
        self.verify([rng.randrange(-8388608, 8388608) for _ in range(32003)])

    def test_state_across_dma_blocks(self):
        rng = random.Random(91)
        values = [rng.randrange(-200000, 200000) for _ in range(4099)]
        values[255] = -8388608
        expected, _, _ = process(values)
        state, actual = State(4096), []
        for start in range(0, len(values), 256):
            block, _, _ = process(values[start:start + 256], state)
            actual += block
        self.assertEqual(actual, expected)

    def test_inplace_and_reset(self):
        values = [-8388608, 8388607, -1, 0] * 64
        self.assertEqual(process(values, inplace=True)[0], process(values)[0])
        state = State(0)
        LIB.audio_processing_reset(C.byref(state))
        self.assertEqual(state.gain, 4096)

    def test_invalid_input_is_transactional(self):
        for value in [-2147483648, -8388609, 8388608, 2147483647]:
            state, stats = State(4096), Stats()
            source = (C.c_int32 * 2)(1, value)
            output = (C.c_int32 * 2)(99, 99)
            self.assertFalse(LIB.audio_processing_process(C.byref(state), source, output, 2, C.byref(stats)))
            self.assertEqual(list(output), [99, 99])
            self.assertEqual(state.gain, 4096)
        state, stats = State(4096), Stats()
        value = C.c_int32(1)
        self.assertFalse(LIB.audio_processing_process(C.byref(state), None, C.byref(value), 1, C.byref(stats)))
        self.assertFalse(LIB.audio_processing_process(C.byref(state), C.byref(value), C.byref(value), 0, C.byref(stats)))


if __name__ == '__main__':
    unittest.main(verbosity=2)
