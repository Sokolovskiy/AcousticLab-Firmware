"""Stage 4 transfer adapted for Extended 522; only ESP32-S3 W16A16 PTQ."""
import json
import csv
import subprocess
import importlib.metadata
import numpy as np
import torch
import onnxruntime as ort
from prepare_stage24_fp32 import ROOT, STAGE4, OUT, EXT, sha
from stage24_model import YAMNet


def main():
    ppq = STAGE4.parent / 'esp32s3_stage3_20261214/deps/esp-ppq'
    head = subprocess.check_output(['git', '-C', str(ppq), 'rev-parse', 'HEAD'], text=True).strip()
    if head != '8af54796548b9b43c0b55420499ad9a300b1bc8c' or importlib.metadata.version('esp-ppq') != '1.3.16':
        raise RuntimeError('Requires the pinned Stage 4 ESP-PPQ')
    torch.set_num_threads(1)
    output = ROOT / 'out/stage24/w16a16'
    output.mkdir(parents=True, exist_ok=False)
    calibration = np.load(STAGE4 / 'prepared/calibration.npy')
    evaluation = np.load(STAGE4 / 'prepared/evaluation.npy')
    inputs = np.concatenate([calibration, evaluation])
    expected = np.load(OUT / 'tflite-reference.npy')
    model = YAMNet().eval()
    with torch.no_grad():
        predicted = np.concatenate([model(torch.from_numpy(row[None])).numpy() for row in inputs])
    onnx = output / 'extended.onnx'
    torch.onnx.export(model, torch.from_numpy(calibration[:1]), str(onnx), opset_version=13,
                      input_names=['mel'], output_names=['scores'], do_constant_folding=True)
    options = ort.SessionOptions()
    options.intra_op_num_threads = 1
    session = ort.InferenceSession(str(onnx), options, providers=['CPUExecutionProvider'])
    onnx_scores = np.concatenate([session.run(None, {'mel': row[None]})[0] for row in inputs])
    checks = {}
    for name, scores in [('torch', predicted), ('onnx', onnx_scores)]:
        checks[name] = dict(passed=bool(np.allclose(scores, expected, atol=2e-5, rtol=2e-4)),
                            max_absolute_error=float(np.max(np.abs(scores-expected))))
    (output / 'fp32-equivalence.json').write_text(json.dumps(checks, indent=2) + '\n')
    if not all(c['passed'] for c in checks.values()):
        raise RuntimeError(f'FP32 parity failed; PTQ blocked: {checks}')
    from esp_ppq.api import espdl_quantize_onnx
    from esp_ppq.executor import TorchExecutor
    graph = espdl_quantize_onnx(str(onnx), str(output / 'model.espdl'),
        [torch.from_numpy(x[None]) for x in calibration], calib_steps=len(calibration),
        input_shape=[1, 1, 96, 64], target='esp32s3', quant_type='w16a16',
        device='cpu', error_report=False, export_test_values=False, export_config=False)
    source = next(iter(graph.inputs.values()))
    target = next(iter(graph.outputs.values()))
    scale = float(source.dest_ops[0].input_quant_config[0].scale)
    out_scale = float(target.source_op.output_quant_config[0].scale)
    rounded = np.floor(evaluation / scale + .5)
    quantized = np.clip(rounded, -32768, 32767).astype(np.int16)
    executor = TorchExecutor(graph, device='cpu')
    results = []
    for row in quantized:
        value = executor.forward(torch.from_numpy(row[None].astype(np.float32)*scale))[0]
        results.append(np.clip(np.floor(value.detach().numpy()[0]/out_scale+.5), -32768, 32767).astype(np.int16))
    results = np.array(results)
    np.save(output / 'outputs.npy', results)
    np.save(output / 'inputs.npy', quantized)
    indices = np.linspace(0, len(evaluation)-1, 8).astype(int)
    (output / 'inputs.bin').write_bytes(quantized[indices].transpose(0, 2, 3, 1).copy().tobytes())
    reference = dict(expected=results[indices].tolist(), evaluation_indices=indices.tolist(),
                     input_scale=scale, output_scale=out_scale, input_shape=[1,96,64,1],
                     output_shape=[1,522], dtype='int16',
                     input_clipped_fraction=float(np.mean((rounded < -32768)|(rounded > 32767))))
    (output / 'reference.json').write_text(json.dumps(reference, indent=2)+'\n')
    rows = ',\n'.join('{' + ','.join(map(str, row)) + '}' for row in reference['expected'])
    (output / 'fixture.h').write_text('#pragma once\n#include <stdint.h>\n' +
        f'#define INPUT_SCALE {scale}f\n#define OUTPUT_SCALE {out_scale}f\n' +
        'static const int16_t expected[8][522] = {\n' + rows + '\n};\n')
    classes = list(csv.DictReader((EXT/'yamnet_extended_class_map.csv').open(encoding='utf-8-sig')))
    (output/'stage24_classes.h').write_text('#pragma once\nstatic const char *const stage24_classes[522] = {\n'+
        ',\n'.join(json.dumps(row['display_name'], ensure_ascii=False) for row in classes)+'\n};\n', encoding='utf-8')
    manifest = dict(source_commit='9300c03599919457a8e04abeb361858b37f390c7',
        source=json.loads((OUT / 'equivalence.json').read_text()), fp32_checks=checks,
        quantization=dict(target='esp32s3', scheme='w16a16', calibration_steps=len(calibration),
            graph_layout='NCHW 1x1x96x64', serialized_layout='NHWC 1x96x64x1',
            input_scale=scale, output_scale=out_scale, output_shape=[1,522], dtype='int16',
            sigmoid_lut_step=next(iter(graph.outputs.values())).source_op.attributes.get('int16_lut_step')),
        licenses=dict(yamnet='https://www.apache.org/licenses/LICENSE-2.0',
            calibration_manifest=str((STAGE4/'data-manifest.json').relative_to(STAGE4.parents[1])),
            calibration_manifest_sha256=sha(STAGE4/'data-manifest.json')),
        runtime='ESP-DL 3.3.17', packages={p: importlib.metadata.version(p) for p in
            ['torch','onnx','onnxruntime','esp-ppq','numpy']},
        artifacts={p.name:sha(p) for p in output.iterdir() if p.is_file()})
    (output / 'manifest.json').write_text(json.dumps(manifest, indent=2)+'\n')
    print(json.dumps(checks))


if __name__ == '__main__':
    main()
