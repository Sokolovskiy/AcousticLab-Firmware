"""Compact model evidence; device mismatch is reported without a tolerance."""
import json
from pathlib import Path
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'out/stage24'


def top5(scores):
    return np.argsort(-scores, axis=1, kind='stable')[:, :5]


def main():
    model = OUT / 'w16a16'
    reference = json.loads((model / 'reference.json').read_text())
    floating = np.load(OUT / 'fp32/tflite-reference.npy')[192:]
    desktop = np.load(model / 'outputs.npy').astype(np.float32)*reference['output_scale']
    result = dict(fp32=json.loads((OUT / 'fp32/equivalence.json').read_text()),
        transfer=json.loads((model / 'fp32-equivalence.json').read_text()),
        quantized_vs_fp32=dict(max_absolute_error=float(np.max(np.abs(desktop-floating))),
            top5_order_changed=int(np.any(top5(desktop)!=top5(floating), axis=1).sum()),
            samples=len(desktop), input_clipped_fraction=reference['input_clipped_fraction'],
            output_zero_fraction=float(np.mean(desktop == 0)),
            intermediate_saturation='not measured; output occupancy is not clipping'))
    capture = OUT / 'device/capture.uart'
    if capture.exists():
        events = [json.loads(line[7:]) for line in capture.read_text(errors='replace').splitlines()
                  if line.startswith('OUTPUT ')]
        errors = [np.max(np.abs(np.array(e['scores'])-reference['expected'][e['sample']])) for e in events]
        historical = json.loads((ROOT / 'tests/espdl_full/reference.json').read_text())
        result['device'] = dict(calls=len(events), max_lsb=int(max(errors)),
            exact_desktop_parity=all(e == 0 for e in errors),
            historical_device_first521_exact=all(e['scores'][:521] == historical['expected'][e['sample']] for e in events),
            historical_desktop_first521_exact=all(a[:521] == b for a, b in zip(reference['expected'], historical['desktop_expected'])),
            drone_max_lsb=max(abs(e['scores'][521]-reference['expected'][e['sample']][521]) for e in events),
            process_us=dict(min=min(e['us'] for e in events), max=max(e['us'] for e in events)),
            restoration=json.loads((OUT / 'device/state.json').read_text()))
    (OUT / 'validation.json').write_text(json.dumps(result, indent=2)+'\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
