"""Verify linked frozen assets and summarize Stage 22 device evidence."""
import argparse
import hashlib
import json
import statistics
from pathlib import Path
from elftools.elf.elffile import ELFFile

p = argparse.ArgumentParser()
p.add_argument('--build', type=Path, required=True)
p.add_argument('--device', type=Path)
p.add_argument('--size', type=Path, help='esp_idf_size JSON2 output')
p.add_argument('--output', type=Path, required=True)
a = p.parse_args()
root = Path(__file__).resolve().parents[1]
reference = json.loads((root / 'tests/espdl_full/reference.json').read_text())
hashes = {}
with (a.build / 'classifier_espdl_full_test.elf').open('rb') as stream:
    elf = ELFFile(stream)
    symbols = elf.get_section_by_name('.symtab')
    for name, size, key in [('stage22_model', reference['model_bytes'], 'model_sha256'),
                            ('stage22_inputs', 8 * 6144 * 2, 'inputs_sha256')]:
        symbol, = symbols.get_symbol_by_name(name)
        assert symbol['st_value'] % 16 == 0
        if name == 'stage22_model':
            end, = symbols.get_symbol_by_name('stage22_model_end')
            assert end['st_value'] - symbol['st_value'] == size
        section = elf.get_section(symbol['st_shndx'])
        stream.seek(section['sh_offset'] + symbol['st_value'] - section['sh_addr'])
        digest = hashlib.sha256(stream.read(size)).hexdigest()
        if digest != reference[key]:
            raise RuntimeError(f'Linked asset mismatch: {name}')
        hashes[key] = digest
summary = {'model': 'Standard YAMNet W16A16, 521 outputs (Stage 4)',
           'linked_assets': hashes,
           'reference_sha256': hashlib.sha256((root / 'tests/espdl_full/reference.json').read_bytes()
                                              .replace(b'\r\n', b'\n')).hexdigest()}
binary = a.build / 'classifier_espdl_full_test.bin'
summary['image'] = {'bin_bytes': binary.stat().st_size,
                    'bin_sha256': hashlib.sha256(binary.read_bytes()).hexdigest()}
if a.size:
    size = json.loads(a.size.read_text())
    summary['image'].update(image_bytes=size['total_size'],
                            static_sram_bytes=sum(row['used'] for row in size['layout']
                                                  if row['name'] in ('DIRAM', 'IRAM')))
if a.device:
    state = json.loads((a.device / 'state.json').read_text())
    if not state['restored'] or state['before_sha256'] != state['after_sha256']:
        raise RuntimeError('Flash restoration not verified')
    transcript = (a.device / 'capture.uart').read_text(errors='replace')
    if 'PASS stage22' not in transcript:
        raise RuntimeError('No hardware PASS')
    memory = [json.loads(line[4:]) for line in transcript.splitlines() if line.startswith('MEM ')]
    result, = [json.loads(line[7:]) for line in transcript.splitlines() if line.startswith('RESULT ')]
    if len(memory) != 14 or result['reference_inferences'] != 120 or result['max_lsb_error'] != 0:
        raise RuntimeError('Incomplete device evidence')
    times = [json.loads(line[5:]) for line in transcript.splitlines() if line.startswith('TIME ')]
    assert len(times) == 120
    assert {(t['cycle'], t['repeat'], t['sample']) for t in times} == {
        (c, r, s) for c in range(3) for r in range(5) for s in range(8)}
    values = sorted(t['us'] for t in times)
    assert values[0] > 0 and sum(values) == result['process_total_us']
    assert result['cycles'] == 3 and result['max_desktop_lsb'] == reference['historical_max_desktop_lsb']
    for cycle in range(3):
        rows = {m['phase']: m for m in memory if m['cycle'] == cycle}
        baseline, = [m for m in memory if m['phase'] == 'after_rejected']
        for key in ['internal_free', 'psram_free']:
            assert rows['destroyed'][key] == baseline[key]
            assert rows['first_inference'][key] == rows['inferred'][key]
    index = .95 * (len(values) - 1)
    lo = int(index)
    latency = dict(min=values[0], mean=statistics.mean(values), median=statistics.median(values),
                   p95=values[lo] + (values[lo + 1] - values[lo]) * (index - lo), max=values[-1])
    summary.update(flash=state, memory=memory, result=result, process_us=latency)
a.output.parent.mkdir(parents=True, exist_ok=True)
a.output.write_text(json.dumps(summary, indent=2) + '\n')
print(json.dumps(summary, indent=2))
