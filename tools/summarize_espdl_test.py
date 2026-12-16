"""Verify linked frozen assets and summarize Stage 21 device evidence."""
import argparse
import hashlib
import json
from pathlib import Path
from elftools.elf.elffile import ELFFile

p = argparse.ArgumentParser()
p.add_argument('--build', type=Path, required=True)
p.add_argument('--device', type=Path)
p.add_argument('--output', type=Path, required=True)
a = p.parse_args()
root = Path(__file__).resolve().parents[1]
reference = json.loads((root / 'tests/espdl/reference.json').read_text())
hashes = {}
with (a.build / 'classifier_espdl_test.elf').open('rb') as stream:
    elf = ELFFile(stream)
    symbols = elf.get_section_by_name('.symtab')
    for name, size, key in [('stage21_model', reference['model_bytes'], 'model_sha256'),
                            ('stage21_inputs', 8 * 6144 * 2, 'inputs_sha256')]:
        symbol, = symbols.get_symbol_by_name(name)
        section = elf.get_section(symbol['st_shndx'])
        stream.seek(section['sh_offset'] + symbol['st_value'] - section['sh_addr'])
        digest = hashlib.sha256(stream.read(size)).hexdigest()
        if digest != reference[key]:
            raise RuntimeError(f'Linked asset mismatch: {name}')
        hashes[key] = digest
summary = {'linked_assets': hashes}
if a.device:
    state = json.loads((a.device / 'state.json').read_text())
    if not state['restored'] or state['before_sha256'] != state['after_sha256']:
        raise RuntimeError('Flash restoration not verified')
    transcript = (a.device / 'capture.uart').read_text(errors='replace')
    if 'PASS stage21' not in transcript:
        raise RuntimeError('No hardware PASS')
    memory = [json.loads(line[4:]) for line in transcript.splitlines() if line.startswith('MEM ')]
    result, = [json.loads(line[7:]) for line in transcript.splitlines() if line.startswith('RESULT ')]
    if len(memory) != 18 or result['reference_inferences'] != 640 or result['max_lsb_error'] != 0:
        raise RuntimeError('Incomplete device evidence')
    summary.update(flash=state, memory=memory, result=result)
a.output.parent.mkdir(parents=True, exist_ok=True)
a.output.write_text(json.dumps(summary, indent=2) + '\n')
print(json.dumps(summary, indent=2))
