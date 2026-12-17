"""Static checks for the fixed probes/toolchain corpus; not a general ABI verifier."""
import json
from pathlib import Path
import re
import struct
import sys

folder = Path(sys.argv[1])
data = (folder / 'toolchain.exe').read_bytes()
symbols = {}
for line in (folder / 'toolchain.map').read_text().splitlines():
    match = re.match(r'\s+[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{8})\s', line)
    if match:
        symbols[match[1]] = int(match[2], 16)
pe = struct.unpack_from('<I', data, 0x3c)[0]
assert data[pe:pe + 4] == b'PE\0\0'
machine, count = struct.unpack_from('<HH', data, pe + 4)
assert machine == 0x1f2, 'Expected Xbox PPCBE image'
optional_size = struct.unpack_from('<H', data, pe + 20)[0]
assert struct.unpack_from('<H', data, pe + 24)[0] == 0x10b
base = struct.unpack_from('<I', data, pe + 24 + 28)[0]
sections = []
for i in range(count):
    header = pe + 24 + optional_size + i * 40
    virtual_size, rva, size, offset = struct.unpack_from('<IIII', data, header + 8)
    sections.append((base + rva, size, offset))

def word(va):
    for start, size, offset in sections:
        if start <= va and va + 4 <= start + size:
            return struct.unpack_from('>I', data, offset + va - start)[0]
    raise ValueError(f'No raw bytes for {va:#x}')

checks = []
def function_words(name):
    pc = symbols[name]
    for offset in range(0, 1024, 4):
        instruction = word(pc + offset)
        yield instruction
        if instruction == 0x4e800020:
            return
    raise ValueError(f'No bounded return in fixture {name}')

def incoming_loads(name):
    # Track frame allocation and copies of SP into a dedicated frame pointer.
    bases = {1: 0}
    loads = []
    for i in function_words(name):
        op, rt, ra, rb = i >> 26, (i >> 21) & 31, (i >> 16) & 31, (i >> 11) & 31
        imm = (i & 0x7fff) - (i & 0x8000)
        if op == 37 and rt == ra == 1:
            bases[1] += imm
        elif op == 14:
            if ra in bases: bases[rt] = bases[ra] + imm
            else: bases.pop(rt, None)
        elif op == 31 and (i >> 1) & 1023 == 444:
            if rt == rb and rt in bases: bases[ra] = bases[rt]
            else: bases.pop(ra, None)
        elif op == 32 and ra in bases:
            offset = bases[ra] + imm
            if offset >= 0x50: loads.append(offset)
            bases.pop(rt, None)
    return sorted(set(loads))

calls = []
for pc in range(symbols['modern_entry'], symbols['modern_fp'], 4):
    instruction = word(pc)
    if instruction >> 26 == 18 and instruction & 1:
        displacement = instruction & 0x03fffffc
        if displacement & 0x02000000:
            displacement -= 0x04000000
        target = (displacement if instruction & 2 else pc + displacement) & 0xffffffff
        calls.append((pc, target))
# At O0, local lambda/template calls need not have public map symbols.
checks.append(dict(name='callback-branch', passed=sum(target == symbols['xdk_callback'] for _,target in calls) == 1,
                   expected=hex(symbols['xdk_callback']), actual=[dict(pc=hex(pc), target=hex(target)) for pc, target in calls]))
for pointer, target in [('relocation_pointer', 'relocation_data'), ('relocation_function', 'modern_entry')]:
    actual = word(symbols[pointer])
    checks.append(dict(name=pointer, passed=actual == symbols[target], expected=hex(symbols[target]), actual=hex(actual)))
# This corpus has a leaf modern_args and no locals: r1-relative lwz reads are its
# two overflow arguments. XDK oracle assembly writes those at 0x54 and 0x5c.
loads = incoming_loads('modern_args')
checks.append(dict(name='overflow-argument-slots', passed=sorted(loads) == [0x54, 0x5c],
                   expected=['0x54', '0x5c'], actual=[hex(x) for x in loads]))
for name, addend, opcode in [('reloc_call_zero',0,18),('reloc_call_later',0,18),
                             ('reloc_call_addend',4,18),('reloc_conditional',0,16)]:
    pc = symbols[name]
    instruction = word(pc)
    mask, sign = (0x03fffffc,0x02000000) if opcode == 18 else (0xfffc,0x8000)
    displacement = instruction & mask
    if displacement & sign:
        displacement -= sign * 2
    actual = (pc + displacement) & 0xffffffff
    expected = symbols['xdk_callback'] + addend
    checks.append(dict(name=name, passed=instruction >> 26 == opcode and actual == expected,
                       expected=hex(expected), actual=hex(actual)))

for name, count in [('args9',9), ('args12',12), ('args16',16)]:
    actual = incoming_loads(name)
    expected = list(range(0x54, 0x54 + (count-8)*8, 8))
    checks.append(dict(name=name, passed=actual == expected,
                       expected=list(map(hex,expected)), actual=list(map(hex,actual))))
outgoing = sorted(i & 0xffff for i in function_words('args_outbound')
                  if i >> 26 == 36 and (i >> 16) & 31 == 1 and (i >> 21) & 31 != 0)
checks.append(dict(name='outbound-i32-slots', passed=outgoing == [0x54,0x5c,0x64,0x6c],
                   expected=['0x54','0x5c','0x64','0x6c'], actual=list(map(hex,outgoing))))
result = dict(scope='fixed corpus static image audit', runtime='not-executed', checks=checks,
              passed=all(check['passed'] for check in checks))
(folder / 'static-audit.json').write_text(json.dumps(result, indent=2) + '\n')
print(json.dumps(result, indent=2))
sys.exit(0 if result['passed'] else 1)
