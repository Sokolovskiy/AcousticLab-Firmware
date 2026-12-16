"""Summarize real device WAV recognition without an accuracy threshold."""
import csv
import json
from pathlib import Path

p=Path(__file__).resolve().parents[1]/'out/stage24'
# Resolve the sibling research repository explicitly; never write to it.
source=Path(__file__).resolve().parents[2]/'AcousticLab/research/yamnet_extended/models/yamnet_extended_class_map.csv'
classes=list(csv.DictReader(source.open(encoding='utf-8-sig')))
records=json.loads((p/'wav/manifest.json').read_text())['records']
lines=(p/'wav-device/capture.uart').read_text(errors='replace').splitlines()
outputs=[json.loads(l[4:]) for l in lines if l.startswith('WAV ')]
frontend=[json.loads(l[9:]) for l in lines if l.startswith('FRONTEND ')]
assert len(outputs)==3 and len(frontend)==3 and 'PASS stage24wav' in lines
results=[]
for event in outputs:
    scores=event['scores']
    assert len(scores)==522
    indices=sorted(range(522),key=lambda i:(-scores[i],i))[:5]
    results.append(dict(sample=event['sample'],category=records[event['sample']]['source_category'],
        inference_us=event['inference_us'],frontend_us=frontend[event['sample']]['us'],
        top5=[dict(index=i,name=classes[i]['display_name'],score=scores[i]) for i in indices]))
(p/'wav-validation.json').write_text(json.dumps(dict(samples=results,accuracy_claim=False),indent=2)+'\n')
print(json.dumps(results,indent=2))
