"""Test whether float64 accumulation accounts for the propagated logit mismatch."""
import json
from pathlib import Path
import numpy as np
import torch
from esp_ppq.parser.native import NativeImporter
from esp_ppq.executor import TorchExecutor

torch.set_num_threads(1)
p=Path(__file__).resolve().parents[1]/'out/stage24'
graph=NativeImporter().build(str(p/'lut-diagnosis/graph.native'))
for variable in graph.variables.values():
    if variable.value is not None and variable.value.is_floating_point():
        variable.value=variable.value.double()
executor=TorchExecutor(graph,device='cpu')
op=next(iter(graph.outputs.values())).source_op
inputs=np.fromfile(p/'w16a16/inputs.bin',dtype=np.int16).reshape(8,1,96,64)
outputs=[]
for row in inputs:
    value=executor.forward(torch.from_numpy(row[None].astype(np.float64)/4096),output_names=[op.inputs[0].name])[0]
    outputs.append(value.detach().numpy()[0])
outputs=np.floor(np.array(outputs)*32+.5).astype(int)
text=(p/'trace-device-fixed/capture.uart').read_text(errors='replace')
device=np.array([json.loads(l[6:])['values'] for l in text.splitlines() if l.startswith('TRACE ') and '"name":"logit"' in l])
result=dict(max_logit_lsb=int(np.max(np.abs(device-outputs))),mismatches=int(np.sum(device!=outputs)),elements=device.size)
(p/'accumulation-analysis.json').write_text(json.dumps(result,indent=2)+'\n')
print(json.dumps(result))
