"""Explicit device smoke/endurance checks; no Flash operations in this runner."""
import argparse
import json
from pathlib import Path
import re
import time
import serial
from esptool.reset import HardReset

p = argparse.ArgumentParser()
p.add_argument('--port',required=True)
p.add_argument('--output',required=True,type=Path)
p.add_argument('--seconds',type=float,default=600)
a = p.parse_args()
a.output.mkdir(parents=True,exist_ok=False)
events = []
ready = False
with serial.Serial(port=None,baudrate=2000000,timeout=.1) as port, (a.output/'capture.uart').open('wb',buffering=0) as capture:
    port.dtr=False;port.rts=False;port.port=a.port;port.open()
    HardReset(port)()
    pending=bytearray()
    def read(duration):
        global ready
        deadline=time.monotonic()+duration
        lines=[]
        while time.monotonic()<deadline:
            block=port.read(8192)
            capture.write(block)
            pending.extend(block)
            while b'\n' in pending:
                raw,_,tail=pending.partition(b'\n');pending[:]=tail
                line=raw.decode(errors='replace').strip()
                if any(marker in line for marker in ['assert failed:','Guru Meditation','abort() was called']):
                    raise RuntimeError('Device abort: '+line[:200])
                if 'rst:0x' in line and ready:
                    raise RuntimeError('Device reset: '+line[:200])
                if 'Audio ready' in line:
                    if ready: raise RuntimeError('Unexpected application restart')
                    ready = True
                event=dict(time=time.monotonic(),utc=time.time(),line=line)
                events.append(event);lines.append(line)
        return lines
    def command(text):
        port.write((text+'\n').encode());port.flush()
    boot=[]
    deadline=time.monotonic()+30
    while time.monotonic()<deadline and not any('Audio ready' in line for line in boot):
        boot.extend(read(1))
    assert any('Audio ready' in line for line in boot),'Missing application readiness'
    released=[]
    sessions=[]
    for index,duration in enumerate([12,12,12,a.seconds]):
        command('CLASSIFY START')
        started=read(4)
        assert any(line=='CLASSIFY START' for line in started),started[-20:]
        if index==0:
            command('STREAM');command('START 256')
            blocked=read(1)
            assert sum('Stop classification before diagnostics' in line for line in blocked)==2
            started.extend(blocked)
        begin=time.monotonic()
        lines=list(started)
        next_status=begin
        while time.monotonic()-begin<duration:
            if time.monotonic()>=next_status:
                command('CLASSIFY STATUS');next_status+=10
            lines.extend(read(min(1,duration-(time.monotonic()-begin))))
        command('CLASSIFY STOP')
        stopped=read(3);lines.extend(stopped)
        assert any(line.startswith('CLASSIFY STOP error=ESP_OK') for line in stopped),'Failed STOP'
        assert any('dma_overflows=0 read_errors=0' in line for line in stopped),'PCM loss or missing counters'
        assert any('heap_ok=1' in line for line in stopped),'Heap integrity failure'
        assert any(line.startswith('TOP5 rank=1 ') for line in lines),'No inference results'
        snapshots=[tuple(map(int,m.groups())) for line in lines if (m:=re.search(r'after_inference_internal=(\d+) after_inference_psram=(\d+)',line))]
        warmed=snapshots[2:]
        if warmed:
            assert len(set(warmed))==1,('Retained heap changed after warmup',warmed)
        totals=[re.search(r'windows=(\d+) inferred=(\d+) replaced=(\d+) cancelled=(\d+) failed=(\d+)',line) for line in stopped if line.startswith('CLASSIFY TOTAL')]
        assert len(totals)==1
        window,inferred,replaced,cancelled,failed=map(int,totals[0].groups())
        assert window==inferred+replaced+cancelled+failed and failed==0
        command('CLASSIFY STATUS')
        memory=read(1)
        snapshot=[re.search(r'classify_status internal=(\d+) psram=(\d+)',line) for line in memory if 'classify_status internal=' in line]
        assert len(snapshot)==1
        released.append(tuple(map(int,snapshot[0].groups())))
        sessions.append(dict(index=index,continuous_seconds=duration,windows=window,inferred=inferred,replaced=replaced,cancelled=cancelled,warmed_heap=warmed))
        print(f'Session {index}: {duration}s, windows={window}, inferred={inferred}, replaced={replaced}',flush=True)
    assert len(set(released[1:]))==1,('Released heap changed between restarts',released)
(a.output/'events.json').write_text(json.dumps(events,indent=2)+'\n')
(a.output/'validation.json').write_text(json.dumps(dict(sessions=sessions,released_heap=released,passed=True),indent=2)+'\n')
print('PASS live device',flush=True)
