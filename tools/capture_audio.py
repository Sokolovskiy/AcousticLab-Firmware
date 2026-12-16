"""Explicit serial capture of paired firmware PCM; artifacts stay outside Git."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import struct
import time
import wave
import zlib

import serial


def hardware_constant(name):
    header = Path(__file__).resolve().parents[1] / 'components/hardware_config/include/hardware_config.h'
    shared = header.parents[2] / 'audio_config/include/audio_config.h'
    match = re.search(r'^#define ' + re.escape(name) + r' (\d+)U?$',
                      header.read_text() + '\n' + shared.read_text(), re.M)
    if not match:
        raise ValueError(f'Missing integer hardware constant: {name}')
    return int(match[1])


def read_exact(port, count):
    data = bytearray()
    deadline = time.monotonic() + 20
    while len(data) < count and time.monotonic() < deadline:
        data.extend(port.read(count - len(data)))
    if len(data) != count:
        raise RuntimeError(f'Truncated transport: expected {count}, received {len(data)}')
    return bytes(data)


def until(port, marker, seconds=20):
    data = bytearray()
    deadline = time.monotonic() + seconds
    while marker not in data and time.monotonic() < deadline:
        data.extend(port.read(1))
    if marker not in data:
        raise RuntimeError(f'Missing {marker!r}: {data[-2000:]!r}')
    return bytes(data)


def reference(values):
    # Independent integer oracle of the frozen Stage 9.1 method, not a gain study.
    state, output, gains = 4096, [], []
    for start in range(0, len(values), 16):
        block = values[start:start + 16]
        peak = max(map(abs, block))
        target = min(4096, 1048576 * 256 // peak) if peak else 4096
        state = target if target < state else min(state + 4, target)
        output.extend(x * state // 256 for x in block)
        gains.extend([state] * len(block))
    return output, gains


def metrics(values):
    n = len(values)
    return dict(samples=n, peak_fs=max(map(abs, values), default=0) / 8388608,
                rms_fs=math.sqrt(sum((x / 8388608) ** 2 for x in values) / n) if n else 0,
                rails=sum(x in (-8388608, 8388607) for x in values),
                nonzero=sum(x != 0 for x in values))


def wav(path, values, rate):
    with wave.open(str(path), 'wb') as stream:
        stream.setparams((1, 3, rate, len(values), 'NONE', 'not compressed'))
        stream.writeframes(b''.join((x & 0xffffff).to_bytes(3, 'little') for x in values))


def run(args):
    output = Path(args.output)
    output.mkdir(parents=True, exist_ok=False)
    logs = bytearray()
    baud = hardware_constant('ACOUSTICLAB_DIAGNOSTIC_BAUD')
    with serial.Serial(port=None, baudrate=baud, timeout=0.2) as port:
        port.dtr = False
        port.rts = False
        port.port = args.port
        port.open()
        if args.reset:
            from esptool.reset import HardReset
            port.baudrate = 115200
            port.reset_input_buffer()
            HardReset(port)()
            logs.extend(until(port, b'Largest free block:'))
            logs.extend(until(port, b'\n'))
            port.baudrate = baud
            # Ready may precede the host baud switch; START remains valid in idle.
            time.sleep(0.5)
        logs.extend(port.read(port.in_waiting))
        port.write(f'START {args.frames}\n'.encode())
        if args.stop_after is not None:
            time.sleep(args.stop_after)
            port.write(b'S')
        logs.extend(until(port, b'send DUMP or DISCARD'))
        logs.extend(until(port, b'\n'))
        port.write(b'DUMP\n')
        header = read_exact(port, 32)
        magic, version, count, rate, overflow, errors, reason, requested = struct.unpack('<8I', header)
        if magic != 0x35445541 or version != 1 or count > args.frames or requested != args.frames:
            raise RuntimeError(f'Invalid header: {header.hex()}')
        payload = read_exact(port, count * 8)
        trailer = read_exact(port, 4)
        wire = header + payload + trailer
        (output / 'capture.uart').write_bytes(wire)
        if zlib.crc32(header + payload) != struct.unpack('<I', trailer)[0]:
            raise RuntimeError('CRC mismatch')
        logs.extend(until(port, b'Audio ready'))
        logs.extend(until(port, b'\n'))
    text = re.sub(r'\x1b\[[0-9;]*m', '', logs.decode('utf-8', errors='replace'))
    (output / 'device.txt').write_text(text, encoding='utf-8', newline='\n')
    samples = struct.unpack(f'<{count * 2}i', payload)
    raw, processed = samples[:count], samples[count:]
    expected, gains = reference(raw)
    raw_metrics, processed_metrics = metrics(raw), metrics(processed)
    fields = {}
    for line in text.splitlines():
        if 'audio_diag:' in line:
            fields.update(dict(re.findall(r'(\w+)=([0-9.]+)', line)))
    active = sum(x < 4096 for x in gains)
    expected_fields = dict(samples=count, active=active, clipped=0, raw_rails=raw_metrics['rails'],
                           processed_rails=processed_metrics['rails'], dma_overflows=overflow, read_errors=errors,
                           raw_peak=raw_metrics['peak_fs'], raw_rms=raw_metrics['rms_fs'],
                           processed_peak=processed_metrics['peak_fs'], processed_rms=processed_metrics['rms_fs'])
    gain_fields = dict(gain_min=min(gains, default=0) / 256, gain_max=max(gains, default=0) / 256,
                       gain_mean=sum(gains) / (256 * count) if count else 0)
    diagnostics_match = all(key in fields and abs(float(fields[key]) - value) < 1e-8
                            for key, value in expected_fields.items())
    diagnostics_match &= all(key in fields and abs(float(fields[key]) - value) < 1e-6
                             for key, value in gain_fields.items())
    if raw_metrics['rms_fs']:
        diagnostics_match &= 'rms_gain' in fields and abs(float(fields['rms_gain']) -
            processed_metrics['rms_fs'] / raw_metrics['rms_fs']) < 1e-6
    checks = dict(crc=True, reference_exact=list(processed) == expected,
                  raw_pcm24=all(-8388608 <= x <= 8388607 for x in raw),
                  no_capture_errors=overflow == 0 and errors == 0,
                  no_clipping=raw_metrics['rails'] == 0 and processed_metrics['rails'] == 0,
                  below_ceiling=processed_metrics['peak_fs'] <= 0.125,
                  complete=(count == requested and reason == 0) if args.stop_after is None else (0 < count < requested and reason == 1),
                  signal_present=raw_metrics['nonzero'] > 0, diagnostics_match=diagnostics_match,
                  no_panic=not re.search(r'(^E \(|Guru Meditation|panic|abort\(|Brownout|watchdog|Stack canary)', text, re.M | re.I))
    wav(output / 'raw.wav', raw, rate)
    wav(output / 'processed.wav', processed, rate)
    result = dict(port=args.port, nominal_sample_rate=rate, requested=requested, captured=count,
                  duration_seconds=count / rate, reason=reason, dma_overflows=overflow, read_errors=errors,
                  raw=raw_metrics, processed=processed_metrics,
                  actual_rms_gain=processed_metrics['rms_fs'] / raw_metrics['rms_fs'] if raw_metrics['rms_fs'] else None,
                  limiter_active_samples=active,
                  gain_min=min(gains, default=0) / 256, gain_max=max(gains, default=0) / 256,
                  gain_mean=sum(gains) / (256 * count) if count else None,
                  checks=checks, memory_lines=[line for line in text.splitlines() if 'audio_memory:' in line],
                  files={p.name: dict(bytes=p.stat().st_size, sha256=hashlib.sha256(p.read_bytes()).hexdigest())
                         for p in output.iterdir() if p.is_file()})
    (output / 'results.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    print(text)
    print(json.dumps(result, indent=2))
    if not all(checks.values()):
        raise SystemExit(1)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', required=True)
    max_frames = hardware_constant('ACOUSTICLAB_AUDIO_RATE_HZ') * hardware_constant('ACOUSTICLAB_AUDIO_MAX_SECONDS')
    parser.add_argument('--frames', type=int, default=max_frames)
    parser.add_argument('--output', required=True)
    parser.add_argument('--reset', action='store_true', help='Explicitly reset device via EN/RTS')
    parser.add_argument('--stop-after', type=float)
    args = parser.parse_args()
    if not 1 <= args.frames <= max_frames:
        parser.error(f'frames must be in 1..{max_frames}')
    run(args)
