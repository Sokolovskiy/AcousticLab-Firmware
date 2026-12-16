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
p.add_argument('--flash-baud', default=921600, type=int)
p.add_argument('--reuse-restored-from', type=Path,
    help='Reuse a just-verified readback when no Flash writer has run since that readback')
p.add_argument('--build', required=True, type=Path)
p.add_argument('--output', required=True, type=Path)
p.add_argument('--stage', default='stage16', choices=['stage16', 'stage17', 'stage21', 'stage22', 'stage24', 'stage24wav'])
p.add_argument('--capture-app', action='store_true', help='Validate the production recording service instead of fixture firmware')
p.add_argument('--stream-app', action='store_true', help='Validate Stage 18 continuous service and WAV coexistence')
p.add_argument('--classify-app', action='store_true')
p.add_argument('--classify-seconds',type=float,default=600)
p.add_argument('--keep-on-success',action='store_true',help='Keep working classification firmware after successful live tests')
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
                        '--baud', str(a.flash_baud), *map(str, args)], stdout=log, stderr=subprocess.STDOUT, check=True)

print(f'Backing up {length} bytes covering all flash writes', flush=True)
if a.reuse_restored_from:
    previous = json.loads((a.reuse_restored_from/'state.json').read_text())
    snapshot = (a.reuse_restored_from/'restored.bin').read_bytes()
    digest = hashlib.sha256(snapshot).hexdigest()
    if not previous['restored'] or digest != previous['before_sha256'] or digest != previous['after_sha256']:
        raise RuntimeError('Reusable Flash snapshot is not verified')
    if len(snapshot) < length:
        extension = a.output.resolve()/'backup-extension.bin'
        esptool('read-flash',str(len(snapshot)),str(length-len(snapshot)),extension)
        snapshot += extension.read_bytes()
    backup.write_bytes(snapshot[:length])
else:
    esptool('read-flash', '0', str(length), backup)
state = {'covered_bytes': length, 'before_sha256': hashlib.sha256(backup.read_bytes()).hexdigest(), 'restored': False}
if a.reuse_restored_from:
    state['snapshot_source'] = str(a.reuse_restored_from.resolve())
(a.output/'state.json').write_text(json.dumps(state, indent=2)+'\n')
test_passed = False
try:
    args = ['write-flash', '--flash-mode', 'dio', '--flash-freq', '80m', '--flash-size', '16MB']
    for offset, path in files:
        args.extend([hex(offset), str(path)])
    esptool(*args)
    if a.classify_app:
        subprocess.run([sys.executable,str(Path(__file__).with_name('check_live_device.py')),
            '--port',a.port,'--output',str(a.output/'live'),'--seconds',str(a.classify_seconds)],check=True)
        test_passed = True
        sys.exit(0)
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
        deadline = time.monotonic()+(600 if a.stage in ('stage22', 'stage24') else 180)
        with (a.output/'capture.uart').open('wb', buffering=0) as capture:
            capture.write(data)
            tail = b''
            while time.monotonic()<deadline:
                block = port.read(4096)
                capture.write(block)
                diagnostic = tail + block
                if a.stage in ('stage21', 'stage22', 'stage24', 'stage24wav') and any(marker in diagnostic for marker in
                        (b'assert failed:', b'Guru Meditation', b'abort() was called')):
                    raise RuntimeError('Device failure; inspect capture.uart')
                tail = (tail+block)[-100:]
                if ('PASS '+a.stage).encode() in tail:
                    break
            else:
                raise RuntimeError('Hardware test timeout; inspect capture.uart')
    print('Device assertions passed', flush=True)
finally:
    if test_passed and a.keep_on_success:
        state['kept_working_firmware'] = True
        print('Verified classification firmware kept',flush=True)
    else:
        print('Restoring covered flash sectors', flush=True)
        esptool('write-flash', '--flash-mode', 'keep', '--flash-freq', 'keep', '--flash-size', 'keep', '0', backup)
        esptool('read-flash', '0', str(length), restored)
        state['after_sha256'] = hashlib.sha256(restored.read_bytes()).hexdigest()
        state['restored'] = state['before_sha256'] == state['after_sha256']
        assert state['restored'], 'Flash restore mismatch'
        print('Flash restored; readback SHA-256 matches', flush=True)
    (a.output/'state.json').write_text(json.dumps(state, indent=2)+'\n')
