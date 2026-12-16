"""Compare captured integer intermediates; never treat LUT error as tolerance."""
import json
from pathlib import Path
import numpy as np

p = Path(__file__).resolve().parents[1] / 'out/stage24'
text = (p/'trace-device-fixed/capture.uart').read_text(errors='replace')
traces = [json.loads(l[6:]) for l in text.splitlines() if l.startswith('TRACE ')]
outputs = [json.loads(l[7:]) for l in text.splitlines() if l.startswith('OUTPUT ')][:8]
report = {}
for name in ['logit', 'conv']:
    events = [e for e in traces if e['name'] == name]
    assert len(events) == (8 if name == 'logit' else 1)
    actual = np.array([e['values'] for e in events])
    exponents = {e['exponent'] for e in events}
    assert len(exponents) == 1
    exponent, = exponents
    expected = np.load(p/'lut-diagnosis'/('logits.npy' if name == 'logit' else 'conv.npy'))
    if name == 'conv':
        expected = expected.transpose(0,2,3,1)
    expected = expected[[e['sample'] for e in events]]
    expected = np.clip(np.floor(expected.reshape(len(events),-1)/(2.**exponent)+.5),-32768,32767).astype(int)
    report[name] = dict(max_lsb=int(np.max(np.abs(actual-expected))),
                        mismatches=int(np.sum(actual!=expected)), elements=actual.size,
                        exponent=exponent)
    if name == 'conv':
        precise = np.load(p/'lut-diagnosis/conv-double.npy').transpose(0,2,3,1)
        precise = precise[[e['sample'] for e in events]].reshape(len(events),-1)
        precise = np.clip(np.floor(precise/(2.**exponent)+.5),-32768,32767).astype(int)
        report['conv_double_accumulation'] = dict(max_lsb=int(np.max(np.abs(actual-precise))),
            mismatches=int(np.sum(actual!=precise)))
    if name == 'logit':
        nearest = (np.floor((actual+32768)/32+.5)*32-32768)*(2.**exponent)
        simulated = np.floor(1/(1+np.exp(-nearest))*16384+.5).astype(int)
        device = np.array([e['scores'] for e in outputs])
        report['device_logit_to_lut'] = dict(max_lsb=int(np.max(np.abs(simulated-device))),
                                            mismatches=int(np.sum(simulated!=device)))
        reference=json.loads((p/'w16a16/reference.json').read_text())
        delta=np.abs(device-np.array(reference['expected']))
        sample,index=np.unravel_index(np.argmax(delta),delta.shape)
        report['largest_score_difference']=dict(sample=int(sample),index=int(index),
            desktop_logit=float(expected[sample,index]*(2.**exponent)),
            device_logit=float(actual[sample,index]*(2.**exponent)),
            desktop_score_lsb=reference['expected'][sample][index],device_score_lsb=int(device[sample,index]),
            score_delta_lsb=int(delta[sample,index]))
(p/'trace-analysis.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps(report,indent=2))
