"""Measure desktop activation prequant clipping without changing quantization."""
import json
from pathlib import Path
import numpy as np
import torch
from esp_ppq.executor import TorchExecutor, TorchQuantizeDelegator
from esp_ppq.parser.native import NativeImporter
from esp_ppq.quantization.qfunction import PPQLinearQuantFunction
from esp_ppq.utils.round import ppq_tensor_round

torch.set_num_threads(1)
p=Path(__file__).resolve().parents[1]/'out/stage24'
graph=NativeImporter().build(str(p/'lut-diagnosis/graph.native'))
executor=TorchExecutor(graph,device='cpu')
stats={}
class Measure(TorchQuantizeDelegator):
    def __init__(self,name):
        super().__init__();self.name=name
    def __call__(self,tensor,config):
        scale,offset=config.scale,config.offset
        if scale.numel()>1:
            shape=[1]*tensor.ndim;shape[config.channel_axis]=-1
            scale,offset=scale.reshape(shape),offset.reshape(shape)
        integer=ppq_tensor_round(tensor/scale,config.rounding)+offset
        counts=stats.setdefault(self.name,dict(elements=0,prequant_clipped=0,upper_boundary=0,lower_boundary=0))
        counts['elements']+=integer.numel()
        counts['prequant_clipped']+=int(((integer<config.quant_min)|(integer>config.quant_max)).sum())
        counts['upper_boundary']+=int((integer>=config.quant_max).sum())
        counts['lower_boundary']+=int((integer<=config.quant_min).sum())
        return PPQLinearQuantFunction(tensor,config)
for op in graph.topological_sort():
    for variable,config in zip(op.inputs+op.outputs,op.input_quant_config+op.output_quant_config):
        if not variable.is_parameter:
            executor.register_quantize_delegate(config,Measure(variable.name))
inputs=np.load(p/'w16a16/inputs.npy').astype(np.float32)/4096
expected=np.load(p/'w16a16/outputs.npy')
for i,row in enumerate(inputs):
    scores=executor.forward(torch.from_numpy(row[None]))[0].detach().numpy()[0]
    integer=np.clip(np.floor(scores*16384+.5),-32768,32767).astype(np.int16)
    np.testing.assert_array_equal(integer,expected[i])
result=dict(samples=len(inputs),reference_unchanged=True,domain='desktop quantization call sites, not device kernel internals',
    boundary_is_not_clipping=True,layers=stats)
(p/'saturation.json').write_text(json.dumps(result,indent=2)+'\n')
print('Quantization call sites:',len(stats),'prequant clipped:',sum(s['prequant_clipped'] for s in stats.values()))
