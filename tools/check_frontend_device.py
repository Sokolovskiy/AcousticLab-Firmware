"""Explicit COM hardware test; restore every overwritten flash sector in finally."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import time
import serial
from esptool.reset import HardReset

p = argparse.ArgumentParser()
p.add_argument('--port', required=True)
p.add_argument('--build', required=True, type=Path)
p.add_argument('--output', required=True, type=Path)
p.add_argument('--stage', default='stage16', choices=['stage16', 'stage17', 'stage21', 'stage22'])
p.add_argument('--capture-app', action='store_true', help='Validate the production recording service instead of fixture firmware')
p.add_argument('--stream-app', action='store_true', help='Validate Stage 18 continuous service and WAV coexistence')
a = p.parse_args()
a.output.mkdir(parents=True, exist_ok=False)
build = a.build.resolve()
flasher = json.loads((build/'flasher_args.json').read_text())
files = [(int(offset, 0), build/name) for offset, name in flasher['flash_files'].items()]
end = max(offset + path.stat().st_size for offset, path in files)
length = (end + 4095) // 4096 * 4096
backup = a.output.resolve()/'before.bin'
restored = a.output.resolve()/'restored.bin'

def esptool(*args):
    with (a.output/'esptool.log').open('ab') as log:
        subprocess.run([sys.executable, '-m', 'esptool', '--chip', 'esp32s3', '--port', a.port,
                        '--baud', '921600', *map(str, args)], stdout=log, stderr=subprocess.STDOUT, check=True)

print(f'Backing up {length} bytes covering all flash writes', flush=True)
esptool('read-flash', '0', str(length), backup)
state = {'covered_bytes': length, 'before_sha256': hashlib.sha256(backup.read_bytes()).hexdigest(), 'restored': False}
(a.output/'state.json').write_text(json.dumps(state, indent=2)+'\n')
try:
    args = ['write-flash', '--flash-mode', 'dio', '--flash-freq', '80m', '--flash-size', '16MB']
    for offset, path in files:
        args.extend([hex(offset), str(path)])
    esptool(*args)
    if a.stream_app:
        subprocess.run([sys.executable, str(Path(__file__).with_name('check_stream_device.py')),
                        '--port', a.port, '--output', str(a.output/'stream')], check=True)
        sys.exit(0)
    if a.capture_app:
        for name, options in [('ambient', ['--reset']), ('partial', ['--frames', '4099']),
                              ('stop', ['--stop-after', '1.5'])]:
            subprocess.run([sys.executable, str(Path(__file__).with_name('capture_audio.py')),
                            '--port', a.port, '--output', str(a.output/name), *options], check=True)
        print('Production recording sessions passed', flush=True)
        sys.exit(0)
    with serial.Serial(port=None, baudrate=921600, timeout=.25) as port:
        port.dtr = False
        port.rts = False
        port.port = a.port
        port.open()
        HardReset(port)()
        data = bytearray()
        deadline = time.monotonic()+30
        while ('READY '+a.stage+'\n').encode() not in data.replace(b'\r\n', b'\n'):
            data.extend(port.read(1))
            if time.monotonic()>deadline:
                raise RuntimeError(f'Missing READY: {data[-2000:]!r}')
        port.write(b'T')
        deadline = time.monotonic()+(600 if a.stage == 'stage22' else 180)
        with (a.output/'capture.uart').open('wb', buffering=0) as capture:
            capture.write(data)
            tail = b''
            while time.monotonic()<deadline:
                block = port.read(4096)
                capture.write(block)
                diagnostic = tail + block
                if a.stage in ('stage21', 'stage22') and any(marker in diagnostic for marker in
                        (b'assert failed:', b'Guru Meditation', b'abort() was called')):
                    raise RuntimeError('Device failure; inspect capture.uart')
                tail = (tail+block)[-100:]
                if ('PASS '+a.stage).encode() in tail:
                    break
            else:
                raise RuntimeError('Hardware test timeout; inspect capture.uart')
    print('Device assertions passed', flush=True)
finally:
    print('Restoring covered flash sectors', flush=True)
    esptool('write-flash', '--flash-mode', 'keep', '--flash-freq', 'keep', '--flash-size', 'keep', '0', backup)
    esptool('read-flash', '0', str(length), restored)
    state['after_sha256'] = hashlib.sha256(restored.read_bytes()).hexdigest()
    state['restored'] = state['before_sha256'] == state['after_sha256']
    (a.output/'state.json').write_text(json.dumps(state, indent=2)+'\n')
    assert state['restored'], 'Flash restore mismatch'
    print('Flash restored; readback SHA-256 matches', flush=True)
