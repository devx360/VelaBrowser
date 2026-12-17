"""Execute fixed ABI fixtures in a strict bounded host instruction model.

Not a substitute for Xenon hardware execution, cache/MMU/OS or unwind tests.
"""
import json
from pathlib import Path
import sys
from ppc_fixture_model import Image, Machine, MASK32, MASK64

folder=Path(sys.argv[1]); image=Image(folder); checks=[]

def check(name,args,expected,kind='i',memory=None):
    m=Machine(image); m.arguments(args)
    try:
        g,f=m.run(name)
        actual=f if kind=='f' else g if kind=='u64' else g&255 if kind=='u8' else g&65535 if kind=='u16' else g&MASK32
        passed=actual==expected
        if memory is not None:
            address,raw=memory
            actual=m.read(address,len(raw)).hex(); expected=raw.hex()
            passed=actual==expected and (g&MASK32)==address
        checks.append(dict(name=name,passed=passed,expected=expected,actual=actual))
    except (KeyError,ValueError,AssertionError,OverflowError) as e:
        checks.append(dict(name=name,passed=False,error=str(e)))

def ints(*xs): return [('i',x) for x in xs]

for seed in (0,1,0x80000001,0xffffff00):
    check('frame_leaf',ints(seed),(seed+1)&MASK32)
    check('frame_call',ints(seed),seed^17)
    check('frame_locals',ints(seed),((seed^23)+seed+seed+19)&MASK32)
    check('frame_retained',ints(seed,2,3,4,5,6),((seed^29)+seed+2*2+3*3+4*4+5*5+6*6)&MASK32)
    check('modern_entry',ints(seed),((seed+55)&MASK32)^10)
    check('args_outbound',ints(seed),(seed+9+2*10+3*11+4*12)&MASK32)

check('args9',ints(*range(1,10)),9)
check('args12',ints(*range(1,13)),9+2*10+3*11+4*12)
check('args16',ints(*range(1,17)),sum((i-8)*i for i in range(9,17)))
check('modern_args',ints(*range(1,11)),sum(i*i for i in range(1,11)))
check('mixed_i',[('i',17),('d',1.25),('i',23),('f',2.5),('i',29)],69)
check('mixed_f',[('i',17),('d',1.25),('i',23),('f',2.5),('i',29)],3.75,'f')
check('wide',[('i',0xf0000001),('u64',0x1234567887654321),('i',0x80000001)],0x1234567887654321+0xf0000001+0x80000001,'u64')
check('floats9',[('d',i+0.25) for i in range(9)],8.5,'f')
check('tail_i',[('i',17),('d',1.25),('i',23),('f',2.5),('i',29),('d',3.25),('i',31),('f',4.5),('i',0x87654321)],0x87654321)
check('pair_return',ints(0x87654321),0x8765432187654322,'u64')
check('pair_arg',[('u64',(13<<32)|17),('i',19)],49)
check('triple_arg',[('u64',(13<<32)|17),('u64',19<<32),('i',23)],72)
for name,count in [('triple_return',3)]:
    raw=b''.join((17+i).to_bytes(4,'big') for i in range(count))
    check(name,ints(0x10001000,17),0,memory=(0x10001000,raw))
check('byte_args',ints(0x81,0xfa,0x8001,0xfedc),(-127+250-32767+0xfedc)&MASK32)
check('fp_live',ints(37),(37^7)+37)
for count in (3,5):
    raw=bytes([17]+list(range(2,count+1)))
    check(f'bytes{count}_return',ints(0x10001000,17),0,memory=(0x10001000,raw))
    packed=int.from_bytes(raw+b'\x00'*(8-count),'big')
    check(f'bytes{count}_arg',[('u64',packed),('i',29)],17+count+29)
check('var_i',ints(7,11,17),35)
check('var_call_i',ints(7),35)
check('var_call_f',[('i',7),('d',1.25),('d',2.5)],3.75,'f')
check('var_call_fixed',[('d',1.25),('d',2.5)],3.75,'f')
check('var_call_ten',ints(7),62)
for name,offset in [('address_low',0x7ffc),('address_carry',0x8000),('address_high',0x10000),('address_negative',-4)]:
    check(name,[],(image.symbols['address_data']+offset)&MASK32)
check('large_frame',ints(37),37+17+37)
check('dynamic_frame',ints(37),11+17+37)
check('aligned_frame',ints(37),13+19+37)
check('fp_retained',[('d',1.25),('d',2.5),('d',3.25),('d',4.5)],11.5,'f')
check('clobber_nonvolatile',ints(37),37^11)
for name,addend in [('reloc_address_ha',0),('reloc_address_addend',0x8000),('reloc_address_hi',0)]:
    check(name,[],(image.symbols['reloc_address_data']+addend)&MASK32)
check('call_mixed',ints(17),69)
check('call_mixed_fp',ints(17),3.75,'f')
check('call_wide',[('i',0xf0000001),('u64',0x1234567887654321)],0x1234567887654321+0xf0000001+0x80000001,'u64')
check('call_pair',ints(13),13+14+19)
check('call_triple',ints(13),13+14+15+23)
for prefix in ('','xdk_'):
    check(prefix+'type_layout',[],4|(4<<4)|(8<<8)|(8<<12)|(2<<16)|(1<<20))
    check(prefix+'char_signed',[],1)
    check(prefix+'one_return',ints(0x87654321),0x21,'u8')
    check(prefix+'two_return',ints(0x87654321),0x4321,'u16')
    check(prefix+'four_return',ints(0x87654321),0x87654321)
    check(prefix+'floats14',[('d',i+0.25) for i in range(14)],25.75,'f')
    check(prefix+'indirect_call',ints(image.symbols['xdk_callback'],17,23),17^23)
    raw=b''.join(x.to_bytes(4,'big') for x in (17,17^7,17^11))
    check(prefix+'triple_nested',ints(0x10001000,17),0,memory=(0x10001000,raw))

# Negative controls mutate an in-memory copy only. Prove the model detects
# upper-half register loss and a wrong stack argument slot.
for name, symbol, match, mutate, arguments, expected in [
    ('reject-word-only-reload','frame_retained',
     lambda i: i>>26==58 and (i>>21)&31>=14,
     lambda i: (i&0x03ffffff)|(32<<26), ints(1,2,3,4,5,6), None),
    ('reject-wrong-argument-slot','args9',
     lambda i: i>>26==32 and (i>>21)&31==3,
     lambda i: i+4, ints(*range(1,10)), 9)]:
    altered=Image(folder); address=altered.symbols[symbol]; changed=False
    for offset in range(0,1024,4):
        pc=address+offset; instruction=int.from_bytes(altered.read(pc,4),'big')
        if match(instruction):
            for va,length,raw,size in altered.sections:
                if va<=pc<va+size:
                    data=bytearray(altered.data)
                    data[raw+pc-va:raw+pc-va+4]=mutate(instruction).to_bytes(4,'big')
                    altered.data=bytes(data); changed=True; break
            break
        if instruction==0x4e800020: break
    assert changed, 'Mutation fixture disappeared'
    m=Machine(altered); m.arguments(arguments)
    try:
        result,_=m.run(symbol)
        detected=expected is not None and result&MASK32!=expected
    except AssertionError:
        detected=True
    checks.append(dict(name=name,passed=detected))

result=dict(scope='bounded host instruction model; not Xbox hardware',
            checks=checks,passed=all(c['passed'] for c in checks))
(folder/'abi-model.json').write_text(json.dumps(result,indent=2)+'\n')
for c in checks:
    if not c['passed']: print(json.dumps(c))
print(f"ABI model: {sum(c['passed'] for c in checks)}/{len(checks)}")
sys.exit(0 if result['passed'] else 1)
