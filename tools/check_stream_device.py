"""Explicit Stage 18 hardware test of the already flashed production firmware.

Use check_frontend_device.py --stream-app for flash backup/restore around this.
Artifacts (UART text, WAV, metrics) stay in the requested ignored output path.
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import time

import serial
from esptool.reset import HardReset
from capture_audio import until


def connect(name, baud=2000000):
    port = serial.Serial(port=None, baudrate=baud, timeout=.1)
    port.dtr = port.rts = False
    port.port = name
    port.open()
    return port


def clean(data):
    return re.sub(r'\x1b\[[0-9;]*m', '', data.decode('utf-8', errors='replace'))


def fields(line):
    return {key: int(value) for key, value in re.findall(r'(\w+)=(\d+)(?=\s|$)', line) if key != 'crc'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', required=True)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    with connect(args.port, 115200) as port:
        HardReset(port)()
        boot = until(port, b'Largest free block:') + until(port, b'\n')
        port.baudrate = 2000000
        time.sleep(.5)
        boot += port.read(port.in_waiting)
    (args.output/'boot.txt').write_text(clean(boot), encoding='utf-8')
    results = []
    for cycle, seconds in enumerate((12, 35, 12)):
        with connect(args.port) as port:
            port.write(b'STREAM\n')
            data = bytearray(until(port, b'Streaming; S stops, ? reports status') + until(port, b'\n'))
            start = time.monotonic()
            asked = False
            while time.monotonic() - start < seconds:
                data.extend(port.read(4096))
                if not asked and time.monotonic() - start > seconds/2:
                    port.write(b'?')
                    asked = True
            port.write(b'S')
            stop_time = time.monotonic()
            data.extend(until(port, b'Audio ready') + until(port, b'\n'))
            latency = time.monotonic() - stop_time
            port.write(b'STOP\nSTATUS\n')  # idempotent stop, retained final metrics
            data.extend(until(port, b'heap_ok=1') + until(port, b'\n'))
            data.extend(until(port, b'heap_ok=1') + until(port, b'\n'))
        text = clean(data)
        (args.output/f'cycle{cycle}.txt').write_text(text, encoding='utf-8')
        assert 'Stream complete status=ESP_OK cleanup=ESP_OK' in text
        assert not re.search(r'(^E \(|panic|abort\(|watchdog|heap_ok=0)', text, re.M | re.I), text
        assert not re.search(r'(dma_overflows|read_errors|clipped|raw_rails|processed_rails)=[1-9]', text)
        states = [line for line in text.splitlines() if 'audio_service: state=' in line]
        final_line = next(line for line in states if 'state=idle' in line)
        final = fields(final_line)
        final['feature_crc32'] = re.search(r' crc=([0-9a-f]{8}) ', final_line)[1]
        assert final['patches'] == 1 + (final['samples']-15600)//8000
        assert final['samples'] > seconds*15000 and final['patches'] > 0
        assert any(fields(line)['patches'] > 0 for line in states if 'state=running' in line)
        assert latency < 2, latency
        assert final['fft_max_us'] < 512000, final
        memory = []
        for line in text.splitlines():
            if 'audio_memory:' in line:
                memory.append(dict(phase=re.search(r'audio_memory: (\w+)', line)[1], **fields(line)))
        active = [m for m in memory if m['phase']=='stream_active']
        released = [m for m in memory if m['phase']=='stream_released']
        for row in active[1:]:
            assert all(row[k]==active[0][k] for k in ('internal','psram','largest_internal','largest_psram'))
        assert 'raw_rms=0.000000000' not in text.split('state=idle',1)[-1]
        results.append(dict(cycle=cycle, seconds=seconds, stop_latency_seconds=latency,
                            final=final, memory=memory))
        (args.output/'results.json').write_text(json.dumps(results, indent=2)+'\n')
        print(f'PASS stream cycle {cycle}: {final}, stop={latency:.3f}s', flush=True)
        if cycle == 0:
            # WAV between stream sessions proves exclusive ownership is released.
            subprocess.run([sys.executable, str(Path(__file__).with_name('capture_audio.py')),
                            '--port', args.port, '--output', str(args.output/'wav'), '--frames', '32000'], check=True)
    freed = [next(m for m in r['memory'] if m['phase']=='stream_released') for r in results]
    for row in freed[1:]:
        assert all(row[k]==freed[0][k] for k in ('internal','psram','largest_internal','largest_psram'))
    print('PASS Stage 18 streaming, WAV, restart, stable heaps and heap integrity', flush=True)


if __name__ == '__main__':
    main()
