"""Check the actual linked Extended model and fixture payloads before flashing."""
import hashlib
import json
import argparse
from pathlib import Path
from elftools.elf.elffile import ELFFile

root = Path(__file__).resolve().parents[1] / 'out/stage24'
p=argparse.ArgumentParser()
p.add_argument('--mode',choices=['model','audio','live'],default='model')
a=p.parse_args()
build,project={'model':('build','classifier_espdl_full_test'),
               'audio':('wav-build','classifier_espdl_audio_test'),
               'live':('live-build','acousticlab_firmware')}[a.mode]
assets=[('stage24_model',root/'w16a16/model.espdl')]
if a.mode=='model': assets.append(('stage24_inputs',root/'w16a16/inputs.bin'))
if a.mode=='audio': assets.append(('stage24_wav',root/'wav/pcm.bin'))
result = {}
with (root / build / (project+'.elf')).open('rb') as stream:
    elf = ELFFile(stream)
    symbols = elf.get_section_by_name('.symtab')
    for name, filename in assets:
        payload = filename.read_bytes()
        symbol, = symbols.get_symbol_by_name(name)
        assert symbol['st_value'] % 16 == 0
        section = elf.get_section(symbol['st_shndx'])
        stream.seek(section['sh_offset']+symbol['st_value']-section['sh_addr'])
        linked = stream.read(len(payload))
        assert linked == payload, name
        result[name] = dict(bytes=len(payload), sha256=hashlib.sha256(linked).hexdigest())
(root / (a.mode+'-linked-assets.json')).write_text(json.dumps(result, indent=2)+'\n')
print(json.dumps(result))
