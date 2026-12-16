"""Compact live timing, memory and user-reported sound examples."""
import hashlib
import json
from pathlib import Path
import re
import numpy as np

p=Path(__file__).resolve().parents[1]/'out/stage24'
events=json.loads((p/'live-endurance/events.json').read_text())
validation=json.loads((p/'live-endurance/validation.json').read_text())
session=-1
active=False
results={}
memory=[]
stacks=[]
frontend=[]
pcm=[]
for event in events:
    line=event['line']
    if line=='CLASSIFY START': session+=1;active=True
    if line.startswith('CLASSIFY STOP'): active=False
    match=re.match(r'TOP5 rank=(\d+) index=(\d+) name=(.*?) score=([\d.]+) window=(\d+) inference_us=(\d+) age_us=(\d+)',line)
    if match:
        rank,index,name,score,window,inference,age=match.groups()
        result=results.setdefault((session,int(window)),dict(session=session,window=int(window),
            received_utc=event['utc'],received_monotonic=event['time'],inference_us=int(inference),age_us=int(age),top5=[]))
        result['top5'].append(dict(rank=int(rank),index=int(index),name=name,score=float(score)))
    match=re.search(r'audio_memory: (\w+) internal=(\d+) psram=(\d+) largest_internal=(\d+) largest_psram=(\d+) min_internal=(\d+) min_psram=(\d+)',line)
    if match:
        phase,*numbers=match.groups()
        memory.append(dict(session=session,active=active,phase=phase,**dict(zip(['internal_free','psram_free','internal_largest','psram_largest','internal_lifetime_min','psram_lifetime_min'],map(int,numbers)))))
    match=re.search(r'capture_stack=(\d+) inference_stack=(\d+)',line)
    if match: stacks.append(dict(session=session,capture_bytes=int(match[1]),inference_bytes=int(match[2])))
    match=re.search(r'fft_max_us=(\d+) step_max_us=(\d+)',line)
    if match: frontend.append(dict(session=session,fft_max_us=int(match[1]),step_max_us=int(match[2])))
    match=re.search(r'state=idle samples=(\d+) patches=(\d+)',line)
    if match:
        samples,patches=map(int,match.groups())
        assert patches==(0 if samples<15600 else 1+(samples-15600)//8000)
        assert patches==validation['sessions'][session]['windows']
        pcm.append(dict(session=session,samples=samples,patches=patches))
for result in results.values():
    assert len(result['top5'])==5
    assert result['top5']==sorted(result['top5'],key=lambda row:(-row['score'],row['index']))
long=[r for r in results.values() if r['session']==3]
assert len(long)>0 and validation['passed']
assert len(validation['sessions'])==4 and validation['sessions'][-1]['continuous_seconds']>=600
assert len(pcm)==4 and pcm[-1]['samples']>=600*16000
def stats(values):
    return dict(min=float(np.min(values)),mean=float(np.mean(values)),median=float(np.median(values)),p95=float(np.percentile(values,95)),max=float(np.max(values)))
timing=dict(samples=len(long),inference_ms=stats([r['inference_us']/1000 for r in long]),
    result_age_ms=stats([r['age_us']/1000 for r in long]),
    host_result_interval_ms=stats(np.diff([r['received_monotonic'] for r in long])*1000))
manual=json.loads((p/'manual-sounds.json').read_text())
phases=[('speech',manual['speech_reply_utc'],manual['completion_utc']-15),
        ('diesel motor',manual['completion_utc']-15,manual['completion_utc']),
        ('birds',manual['nature_start_utc'],manual['nature_completion_utc'])]
examples=[]
for name,start,end in phases:
    candidates=[r for r in long if start<=r['received_utc']<=end]
    assert candidates,(name,'No results in the user-reported interval')
    chosen=candidates[len(candidates)//2]
    examples.append(dict(user_reported_sound=name,boundary_basis='Approximate chat receipt times; diesel is trailing15s because duration was not supplied',
        interval_utc=[start,end],result_count=len(candidates),selection='Middle result by receive time',representative=chosen))
size=json.loads((p/'live-size.json').read_text())
binary=p/'live-build/acousticlab_firmware.bin'
compact_sessions=[]
for row in validation['sessions']:
    row=dict(row)
    snapshots=row.pop('warmed_heap')
    row['warmed_heap']=dict(observations=len(snapshots),unique=sorted(set(map(tuple,snapshots))))
    compact_sessions.append(row)
active_memory=[m for m in memory if m['session']==3 and m['active'] and m['phase']=='classify_status']
memory_summary=dict(boot=next(m for m in memory if m['phase']=='idle'),
    long_session_current_ranges={key:[min(m[key] for m in active_memory),max(m[key] for m in active_memory)]
        for key in ['internal_free','psram_free','internal_largest','psram_largest','internal_lifetime_min','psram_lifetime_min']},
    released=[m for m in memory if m['phase']=='classify_status' and not m['active']])
summary=dict(passed=True,sessions=compact_sessions,released_heap=validation['released_heap'],timing=timing,
    memory=memory_summary,stack_high_water=stacks,frontend=frontend,pcm=pcm,manual_examples=examples,
    image=dict(bin_bytes=binary.stat().st_size,sha256=hashlib.sha256(binary.read_bytes()).hexdigest(),
        image_bytes=size['total_size'],static_sram_bytes=sum(row['used'] for row in size['layout'] if row['name'] in ['DIRAM','IRAM'])),
    notes=['Lifetime minima span the whole boot, including previous sessions.',
           'Result age starts at frontend start, not at the ADC.',
           'Host receive intervals include serial read batching.',
           'Sound labels are user-reported; this is not an accuracy certification.'])
(p/'live-validation.json').write_text(json.dumps(summary,indent=2)+'\n')
print(json.dumps(dict(timing=timing,stacks=stacks,frontend=frontend,image=summary['image']),indent=2))
