"""Isolate exported sigmoid LUT semantics against frozen device outputs."""
import json
from pathlib import Path
import sys
import pickle
import shutil
sys.dont_write_bytecode = True
import numpy as np
import torch
from esp_ppq.api import espdl_quantize_onnx
from esp_ppq.executor import TorchExecutor
from prepare_stage24_fp32 import ROOT, STAGE4, sha

torch.set_num_threads(1)
base = ROOT / 'out/stage24'
out = base / 'lut-diagnosis'
out.mkdir(exist_ok=True)
cal = np.load(STAGE4 / 'prepared/calibration.npy')
if (out/'graph.pkl').exists():
    from esp_ppq.parser.native import NativeImporter
    from esp_ppq.core import PPQ_CONFIG
    with (out/'graph.native').open('wb') as stream:
        pickle.dump('PPQ GRAPH DEFINITION', stream)
        pickle.dump(PPQ_CONFIG.VERSION, stream)
        stream.write((out/'graph.pkl').read_bytes())
    graph = NativeImporter().build(str(out/'graph.native'))
else:
    # PPQ normalizes its ONNX input in place; preserve the validated export.
    shutil.copyfile(base/'w16a16/extended.onnx',out/'diagnostic-input.onnx')
    graph = espdl_quantize_onnx(str(out/'diagnostic-input.onnx'), str(out/'model.espdl'),
        [torch.from_numpy(x[None]) for x in cal], calib_steps=len(cal),
        input_shape=[1,1,96,64], target='esp32s3', quant_type='w16a16',
        device='cpu', error_report=False, export_test_values=False, export_config=False)
    (out/'graph.pkl').write_bytes(pickle.dumps(graph))
if not (out/'graph.native').exists():
    from esp_ppq.core import PPQ_CONFIG
    (out/'graph.native').write_bytes(pickle.dumps('PPQ GRAPH DEFINITION')+
        pickle.dumps(PPQ_CONFIG.VERSION)+(out/'graph.pkl').read_bytes())
from esp_ppq.parser.espdl.FlatBuffers.Dl.Model import Model
def tensors(path):
    g = Model.GetRootAs(path.read_bytes()[16:], 0).Graph()
    return {g.Initializer(i).Name(): g.Initializer(i) for i in range(g.InitializerLength())}
old, new = tensors(base/'w16a16/model.espdl'), tensors(out/'model.espdl')
assert old.keys() == new.keys()
for name in old:
    a, b = old[name], new[name]
    assert np.array_equal(a.DimsAsNumpy(), b.DimsAsNumpy()), name
    assert np.array_equal(a.ExponentsAsNumpy(), b.ExponentsAsNumpy()), name
    def raw(t):
        offset = t._tab.Offset(20)
        if not offset:
            return b''
        start = t._tab.Vector(offset)
        return bytes(t._tab.Bytes[start:start+t.RawDataLength()*16])
    assert raw(a) == raw(b), name
op = next(iter(graph.outputs.values())).source_op
print('LAST OP', op.type, op.attributes)
executor = TorchExecutor(graph, device='cpu')
conv = next(o for o in graph.topological_sort() if o.type == 'Conv')
serialized = Model.GetRootAs((base/'w16a16/model.espdl').read_bytes()[16:],0).Graph()
first_output = serialized.Node(0).Output(0).decode()
(base/'w16a16/trace_names.h').write_text('#define LOGIT_NAME '+json.dumps(op.inputs[0].name)+
    '\n#define CONV_NAME '+json.dumps(first_output)+'\n')
ref = json.loads((base/'w16a16/reference.json').read_text())
inputs = np.fromfile(base/'w16a16/inputs.bin', dtype=np.int16).reshape(8,1,96,64)
logits = []
conv_outputs = []
double_outputs = []
from esp_ppq.quantization.qfunction import PPQLinearQuantFunction
import torch.nn.functional as F
print('CONV', conv.attributes)
for row in inputs:
    values = executor.forward(torch.from_numpy(row[None].astype(np.float32)*ref['input_scale']), output_names=[op.inputs[0].name, first_output, conv.inputs[0].name])
    logits.append(values[0].detach().numpy()[0])
    conv_outputs.append(values[1].detach().numpy()[0])
    args = [values[2]] + [v.value for v in conv.inputs[1:]]
    args = [PPQLinearQuantFunction(v, c).double() for v,c in zip(args,conv.input_quant_config)]
    pads = conv.attributes['pads']
    args[0] = F.pad(args[0], [pads[1],pads[3],pads[0],pads[2]])
    value = F.relu(F.conv2d(*args, stride=conv.attributes.get('strides',[1,1]),
        padding=0, dilation=conv.attributes.get('dilations',[1,1]), groups=conv.attributes.get('group',1))
    )
    double_outputs.append(value.detach().numpy()[0])
logits = np.array(logits)
scale = float(op.input_quant_config[0].scale)
np.save(out/'logits.npy', logits)
np.save(out/'conv.npy', np.array(conv_outputs))
np.save(out/'conv-scale.npy', conv.output_quant_config[0].scale.numpy())
np.save(out/'conv-double.npy', np.array(double_outputs))
print('SIGMOID', op.name, 'input_scale', scale, 'attributes', op.attributes)
device = [json.loads(l[7:]) for l in (base/'device/capture.uart').read_text().splitlines() if l.startswith('OUTPUT ')][:8]
for step in [1,16,32,64,128,256]:
    q = np.floor(logits/scale+.5)
    nearest = (np.floor((q+32768)/step+.5)*step-32768)*scale
    scores = np.floor(1/(1+np.exp(-nearest))/ref['output_scale']+.5).astype(int)
    actual = np.array([e['scores'] for e in device])
    print('STEP',step,'max_lsb',int(np.max(np.abs(scores-actual))),'mismatch',int(np.sum(scores!=actual)))
