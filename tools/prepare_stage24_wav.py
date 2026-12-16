"""Prepare three licensed frozen evaluation WAV excerpts for the device pipeline."""
import json
import math
import hashlib
from pathlib import Path
import numpy as np
import soundfile as sf
from scipy.signal import resample_poly
from prepare_stage24_fp32 import ROOT, SOURCE, STAGE4, sha

out = ROOT/'out/stage24/wav'
out.mkdir(exist_ok=False)
manifest = json.loads((STAGE4/'data-manifest.json').read_text())
records = []
arrays = []
for category in ['Speech','clock_alarm','rain']:
    record = next(r for r in manifest['records'] if r['source_category']==category and r['split']=='evaluation')
    source = SOURCE/'research/non_music_expansion_20261213'/record['path']
    assert sha(source) == record['sha256']
    audio, rate = sf.read(source,dtype='float32',always_2d=True)
    audio = audio.mean(axis=1)
    divisor = math.gcd(rate,16000)
    audio = resample_poly(audio,16000//divisor,rate//divisor).astype(np.float32)
    start = max(0,(len(audio)-15600)//2)
    window = audio[start:start+15600]
    assert len(window)==15600
    pcm = np.clip(np.rint(window*8388608),-8388608,8388607).astype('<i4')
    arrays.append(pcm)
    target = out/(category+'.wav')
    sf.write(target,pcm.astype(np.float64)/8388608,16000,subtype='PCM_24')
    compact={k:record[k] for k in ['split','category','record_id','path','sha256','source_category','license','attribution','source_url']}
    compact['original_annotation_sha256']=hashlib.sha256(json.dumps(record['original_annotation'],sort_keys=True).encode()).hexdigest()
    records.append(dict(compact,excerpt_start_sample=start,excerpt_samples=15600,
        wav_sha256=sha(target),adaptation='mono mean, resample_poly to16k, center0.975s, PCM24; device Gain16+Limiter'))
(out/'pcm.bin').write_bytes(np.array(arrays).tobytes())
(out/'manifest.json').write_text(json.dumps(dict(records=records,pcm_sha256=sha(out/'pcm.bin')),indent=2)+'\n')
print([(r['source_category'],r['path']) for r in records])
