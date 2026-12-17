"""Bounded static LR/stack analysis of straight-line PPC fixtures, not emulation.

Reads linked instructions, tracks only SP-relative addresses and LR provenance.
The separate GPR-width observation is deliberately NOT a passing ABI claim.
"""
import json
from pathlib import Path
import re
import struct
import sys

folder = Path(sys.argv[1])
data = (folder / 'toolchain.exe').read_bytes()
symbols = {}
for line in (folder / 'toolchain.map').read_text().splitlines():
    m = re.match(r'\s+[\da-fA-F]{4}:[\da-fA-F]{8}\s+(\S+)\s+([\da-fA-F]{8})\s', line)
    if m:
        symbols[m[1]] = int(m[2], 16)
pe = struct.unpack_from('<I', data, 0x3c)[0]
assert data[pe:pe+4] == b'PE\0\0'
machine, count = struct.unpack_from('<HH', data, pe+4)
assert machine == 0x1f2
optional = struct.unpack_from('<H', data, pe+20)[0]
assert struct.unpack_from('<H', data, pe+24)[0] == 0x10b
base = struct.unpack_from('<I', data, pe+52)[0]
sections = []
for i in range(count):
    _, rva, size, raw = struct.unpack_from('<IIII', data, pe+24+optional+i*40+8)
    sections.append((base+rva, size, raw))

def word(pc):
    for va, size, raw in sections:
        if va <= pc and pc+4 <= va+size:
            return struct.unpack_from('>I', data, raw+pc-va)[0]
    raise ValueError('Instruction outside raw sections')

def signed16(value):
    return (value & 0x7fff) - (value & 0x8000)

def inspect(name, nonleaf):
    registers = {1: ('sp', 0)}
    memory = {}
    lr = ('lr', 0)
    stores, saves, loads, frames, spills = [], [], [], [], []
    calls = 0
    returned = False
    for pc in range(symbols[name], symbols[name]+512, 4):
        ins = word(pc)
        op, rt, ra = ins >> 26, (ins >> 21) & 31, (ins >> 16) & 31
        imm = signed16(ins)
        if ins == 0x4e800020:
            returned = True
            break
        if ins & 0xfc1fffff == 0x7c0802a6:  # mflr
            registers[rt] = lr
        elif ins & 0xfc1fffff == 0x7c0803a6:  # mtlr
            lr = registers.get(rt)
        elif op == 18 and ins & 1:  # direct bl
            calls += 1
            lr = ('nested-return', pc+4)
            for reg in [0] + list(range(3, 13)):
                registers.pop(reg, None)
        elif op == 18 or op == 16:
            raise ValueError(f'Unexpected control flow in {name}')
        elif op == 14:  # addi; only retain stack-pointer provenance
            value = registers.get(ra) if ra else None
            registers[rt] = ('sp', value[1]+imm) if value and value[0] == 'sp' else None
        elif op == 31 and (ins >> 1) & 1023 == 444:  # or / mr
            rb = (ins >> 11) & 31
            registers[ra] = registers.get(rt) if rt == rb else None
        elif op in (32, 36, 37, 50, 54, 58, 62):
            address = registers.get(ra)
            if address is None or address[0] != 'sp':
                raise ValueError(f'Untracked memory base in {name} at {pc:#x}')
            width = 8 if op in (50, 54, 58, 62) else 4
            displacement = signed16(ins & 0xfffc) if op in (58, 62) else imm
            offset = address[1] + displacement
            if op in (36, 37, 54, 62):
                value = registers.get(rt) if op != 54 else None
                stores.append((offset, width, rt, value))
                # Invalidate intersecting words, so an overwritten LR cannot pass.
                for key in list(memory):
                    if offset < key+4 and key < offset+width:
                        del memory[key]
                memory[offset] = value
                if value == ('lr', 0):
                    saves.append(offset)
                if rt >= 14 and op in (36, 62):
                    spills.append(dict(register=rt, width=width, offset=offset))
                if op == 37:
                    assert rt == ra == 1
                    registers[1] = ('sp', offset)
                    frames.append(-offset)
            elif op in (32, 58):
                registers[rt] = memory.get(offset)
                if registers[rt] == ('lr', 0):
                    loads.append(offset)
        # Arithmetic on fixture argument registers is irrelevant to LR/SP.
    expected = [-8] if nonleaf else []
    collisions = [s[:3] for s in stores if nonleaf and s[0] < 0 and s[0]+s[1] > -8 and s[3] != ('lr', 0)]
    check = dict(name=name, passed=returned and lr == ('lr', 0) and
                 registers.get(1) == ('sp', 0) and saves == loads == expected and
                 not collisions and all(x > 0 and x % 16 == 0 for x in frames) and
                 bool(calls) == nonleaf and all(s['width'] == 8 for s in spills),
                 lr_saves=saves, lr_loads=loads, frame_sizes=frames,
                 lr_collisions=collisions, nonvolatile_spills=spills)
    return check

checks = [inspect(name, nonleaf) for name, nonleaf in [
    ('frame_leaf', False), ('frame_call', True), ('frame_locals', True),
    ('frame_retained', True), ('modern_entry', True), ('args_outbound', True)]]
result = dict(scope='straight-line LR/stack fixtures only', runtime='not-executed',
              checks=checks, passed=all(c['passed'] for c in checks),
              limitations='Fixed corpus only; dynamic frames, unwind and hardware are separate checks.')
(folder / 'frame-audit.json').write_text(json.dumps(result, indent=2)+'\n')
print(json.dumps(result, indent=2))
sys.exit(0 if result['passed'] else 1)
