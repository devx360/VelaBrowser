"""Strict, bounded PPC instruction model for our ABI fixtures.

This is an independent host-side check of emitted instructions, not Xbox CPU
emulation or hardware validation. Unknown instructions raise, never act as NOP.
"""
import re
import struct
from pathlib import Path

MASK64 = (1 << 64) - 1
MASK32 = (1 << 32) - 1

def sext(value, bits):
    value &= (1 << bits) - 1
    return value - (1 << bits) if value & (1 << (bits-1)) else value

def rot(value, shift, bits):
    shift %= bits
    return ((value << shift) | (value >> ((bits-shift) % bits))) & ((1 << bits)-1)

def mask(mb, me, bits):
    return sum(1 << (bits-1-i) for i in range(bits)
               if (mb <= i <= me if mb <= me else i >= mb or i <= me))

class Image:
    def __init__(self, folder):
        folder = Path(folder)
        self.data = (folder/'toolchain.exe').read_bytes()
        self.symbols = {}
        for line in (folder/'toolchain.map').read_text().splitlines():
            m = re.match(r'\s+[\da-fA-F]{4}:[\da-fA-F]{8}\s+(\S+)\s+([\da-fA-F]{8})\s', line)
            if m: self.symbols[m[1]] = int(m[2], 16)
        pe = struct.unpack_from('<I', self.data, 0x3c)[0]
        assert self.data[pe:pe+4] == b'PE\0\0'
        assert struct.unpack_from('<H', self.data, pe+4)[0] == 0x1f2
        count = struct.unpack_from('<H', self.data, pe+6)[0]
        optional = struct.unpack_from('<H', self.data, pe+20)[0]
        base = struct.unpack_from('<I', self.data, pe+52)[0]
        self.sections = []
        for i in range(count):
            vs, rva, size, raw = struct.unpack_from('<IIII', self.data, pe+24+optional+i*40+8)
            self.sections.append((base+rva, max(vs,size), raw, size))

    def read(self, address, size):
        for va, length, raw, raw_size in self.sections:
            if va <= address and address+size <= va+length:
                off = address-va
                return bytes(self.data[raw+off+j] if off+j < raw_size else 0 for j in range(size))
        raise ValueError(f'Outside image: {address:#x}')

class Machine:
    STOP = 0xdead0000
    SP = 0x10080000
    def __init__(self, image):
        self.image = image
        self.g = [((0xabc00000+i)<<32) | (0x76540000+i) for i in range(32)]
        self.g[1] = self.SP
        self.f = [i+0.375 for i in range(32)]
        self.lr = self.STOP
        self.ctr = 0
        self.cr = [bool(i % 3) for i in range(32)]
        self.initial_cr = self.cr[:]
        self.mem = {}
        self.stores = []
        self.initial_g = self.g[:]
        self.initial_f = self.f[:]
        self.calls = []

    def read(self, address, size):
        address &= MASK32
        if all(address+j in self.mem for j in range(size)):
            return bytes(self.mem[address+j] for j in range(size))
        if 0x10000000 <= address < 0x10100000:
            return bytes(self.mem.get(address+j, 0xa5) for j in range(size))
        raw = self.image.read(address,size)
        return bytes(self.mem.get(address+j, raw[j]) for j in range(size))

    def store(self, address, raw):
        address &= MASK32
        # Only fixture stack/scratch RAM or mapped image data is writable.
        if not 0x10000000 <= address < 0x10100000:
            self.image.read(address,len(raw))
        self.stores.append((address,len(raw)))
        for j,b in enumerate(raw): self.mem[address+j] = b

    def integer(self, address, size): return int.from_bytes(self.read(address,size),'big')
    def put(self, address, value, size): self.store(address,(value & ((1<<(size*8))-1)).to_bytes(size,'big'))

    def arguments(self, values):
        """XDK oracle contract: (i/u64/f/d, value); caller's home slots."""
        fp = 1
        for i,(kind,value) in enumerate(values):
            slot = self.SP+16+8*i
            if kind in ('f','d'):
                if fp <= 13: self.f[fp] = float(value); fp += 1
                else: self.store(slot+(4 if kind=='f' else 0), struct.pack('>f' if kind=='f' else '>d',value))
            elif i < 8:
                self.g[3+i] = value & (MASK64 if kind=='u64' else MASK32)
            else:
                self.put(slot+(0 if kind=='u64' else 4),value,8 if kind=='u64' else 4)

    def callback(self):
        a,b = self.g[3]&MASK32,self.g[4]&MASK32
        self.calls.append((a,b))
        # Deliberately destroy every caller-volatile GPR and FP register.
        for i in [0]+list(range(3,13)): self.g[i] = 0xfedcba9876540000+i
        for i in range(14): self.f[i] = -9000.25-i
        self.g[3] = a ^ b

    def run(self, name, limit=20000):
        pc = self.image.symbols[name]
        for step in range(limit):
            if pc == self.STOP:
                assert self.g[1] == self.SP, 'SP not restored'
                for i in [2,13]+list(range(14,32)):
                    assert self.g[i] == self.initial_g[i], f'r{i} not preserved in full: {self.g[i]:016x}'
                for i in range(14,32):
                    assert self.f[i] == self.initial_f[i], f'f{i} not preserved'
                assert self.cr[8:20] == self.initial_cr[8:20], 'CR2..CR4 not preserved'
                return self.g[3], self.f[1]
            if pc == self.image.symbols.get('xdk_callback'):
                self.callback(); pc = self.lr & MASK32; continue
            if pc == self.image.symbols.get('xdk_touch'):
                value=self.integer(self.g[3],1)+self.integer(self.g[3]+self.g[4]-1,1)
                self.callback(); self.g[3]=value; pc=self.lr&MASK32; continue
            ins = int.from_bytes(self.image.read(pc,4),'big')
            op,rt,ra,rb = ins>>26,(ins>>21)&31,(ins>>16)&31,(ins>>11)&31
            imm = sext(ins,16); nxt = (pc+4)&MASK32
            xo = (ins>>1)&1023
            base = self.g[ra] if ra else 0
            result = None
            if op in (14,15): self.g[rt] = (base+(imm<<(16 if op==15 else 0)))&MASK64
            elif op in (12,13): self.g[rt]=(self.g[ra]+imm)&MASK64
            elif op==8: self.g[rt]=(imm-self.g[ra])&MASK64
            elif op == 7: self.g[rt] = (self.g[ra]*imm)&MASK64
            elif op in (24,25,26,27,28,29):
                value = (ins&0xffff) << (16 if op in (25,27,29) else 0)
                result = self.g[rt] | value if op in (24,25) else self.g[rt]^value if op in (26,27) else self.g[rt]&value
                self.g[ra] = result
            elif op in (20,21,23):
                shift = (self.g[rb]&31) if op==23 else rb
                m = mask((ins>>6)&31,(ins>>1)&31,32)
                result = rot(self.g[rt]&MASK32,shift,32)&m
                if op==20: result |= self.g[ra]&(~m&MASK64)
                self.g[ra] = result
            elif op == 30:
                shift = rb | ((ins&2)<<4)
                mb = ((ins>>6)&31) | (ins&32)
                sub = (ins>>2)&7
                if sub==0: m=mask(mb,63,64)
                elif sub==1: m=mask(0,mb,64)
                elif sub in (2,3): m=mask(mb,63-shift,64)
                else: raise ValueError(f'Unsupported MD instruction {ins:08x}')
                result = rot(self.g[rt],shift,64)&m
                if sub==3: result |= self.g[ra]&(~m&MASK64)
                self.g[ra] = result
            elif op in (32,33,34,35,36,37,38,39,40,41,42,43,44,45,48,50,52,54,58,62):
                ds = op in (58,62)
                off = sext(ins&0xfffc,16) if ds else imm
                address = (base+off)&MASK32
                size = 8 if op in (50,54,58,62) else 1 if op in (34,35,38,39) else 2 if op in (40,41,42,43,44,45) else 4
                update = (ins&3)==1 if ds else op in (33,35,37,39,41,43,45)
                if op in (36,37,38,39,44,45,62): self.put(address,self.g[rt],size)
                elif op in (52,54): self.store(address,struct.pack('>f' if size==4 else '>d',self.f[rt]))
                elif op in (48,50): self.f[rt] = struct.unpack('>f' if size==4 else '>d',self.read(address,size))[0]
                else:
                    value = self.integer(address,size)
                    if op in (42,43): value=sext(value,16)&MASK64
                    self.g[rt]=value
                if update: self.g[ra]=address
            elif op in (10,11) or (op==31 and xo in (0,32)):
                unsigned = op==10 or (op==31 and xo==32)
                bits = 64 if ins&(1<<21) else 32
                a=self.g[ra]&((1<<bits)-1)
                b=(ins&0xffff if unsigned else imm) if op in (10,11) else self.g[rb]
                b &= (1<<bits)-1
                if not unsigned: a,b=sext(a,bits),sext(b,bits)
                field=(ins>>23)&7
                self.cr[field*4:field*4+4]=[a<b,a>b,a==b,False]
            elif op==19 and xo in (193,289,449,257,33,129,417,225):
                a,b=self.cr[ra],self.cr[rb]
                self.cr[rt]={193:a^b,289:not(a^b),449:a or b,257:a and b,
                             33:not(a or b),129:a and not b,417:a or not b,
                             225:not(a and b)}[xo]
            elif op == 18:
                disp=sext(ins&0x03fffffc,26)
                if ins&1: self.lr=nxt
                nxt=(disp if ins&2 else pc+disp)&MASK32
            elif op==16 or (op==19 and xo in (16,528)):
                bo,bi=rt,ra
                if not bo&4: self.ctr=(self.ctr-1)&MASK64
                ctr_ok=bool(bo&4) or ((self.ctr!=0) != bool(bo&2))
                cr_ok=bool(bo&16) or (self.cr[bi]==bool(bo&8))
                if ctr_ok and cr_ok:
                    target=(sext(ins&0xfffc,16) if ins&2 else pc+sext(ins&0xfffc,16)) if op==16 else self.lr if xo==16 else self.ctr
                    if ins&1: self.lr=nxt
                    nxt=target&MASK32
            elif op==31:
                if xo in (21,53,149,181,23,55,151,183,87,215,279,343,407):
                    address=(base+self.g[rb])&MASK32
                    size=8 if xo in (21,53,149,181) else 1 if xo in (87,215) else 2 if xo in (279,343,407) else 4
                    if xo in (149,181,151,183,215,407): self.put(address,self.g[rt],size)
                    else:
                        value=self.integer(address,size)
                        self.g[rt]=sext(value,16)&MASK64 if xo==343 else value
                    if xo in (53,181,55,183): self.g[ra]=address
                elif xo==19: self.g[rt]=sum(int(bit)<<(31-i) for i,bit in enumerate(self.cr))
                elif xo==144:
                    fields=(ins>>12)&255
                    for field in range(8):
                        if fields&(128>>field):
                            for i in range(field*4,field*4+4): self.cr[i]=bool(self.g[rt]&(1<<(31-i)))
                elif xo==104: self.g[rt]=(-self.g[ra])&MASK64
                elif xo in (339,467):
                    spr=((ins>>16)&31)|(((ins>>11)&31)<<5)
                    if spr not in (8,9): raise ValueError(f'Unsupported SPR {spr}')
                    if xo==339: self.g[rt]=self.lr if spr==8 else self.ctr
                    elif spr==8: self.lr=self.g[rt]
                    else: self.ctr=self.g[rt]
                elif xo==266: self.g[rt]=(self.g[ra]+self.g[rb])&MASK64
                elif xo==40: self.g[rt]=(self.g[rb]-self.g[ra])&MASK64
                elif xo==444: self.g[ra]=self.g[rt]|self.g[rb]
                elif xo==316: self.g[ra]=self.g[rt]^self.g[rb]
                elif xo==28: self.g[ra]=self.g[rt]&self.g[rb]
                elif xo in (954,922,986): self.g[ra]=sext(self.g[rt],{954:8,922:16,986:32}[xo])&MASK64
                elif xo in (24,536):
                    shift=self.g[rb]&63
                    self.g[ra]=0 if shift>=32 else ((self.g[rt]<<shift)&MASK32 if xo==24 else (self.g[rt]&MASK32)>>shift)
                elif xo in (27,539):
                    shift=self.g[rb]&127
                    self.g[ra]=0 if shift>=64 else ((self.g[rt]<<shift)&MASK64 if xo==27 else self.g[rt]>>shift)
                else: raise ValueError(f'Unsupported XO {xo}, {ins:08x} at {pc:#x}')
            elif op in (59,63):
                sub=(ins>>1)&31
                fc=(ins>>6)&31
                if xo==72: self.f[rt]=self.f[rb]
                elif xo==12: self.f[rt]=struct.unpack('>f',struct.pack('>f',self.f[rb]))[0]
                elif sub==21: self.f[rt]=self.f[ra]+self.f[rb]
                elif sub==20: self.f[rt]=self.f[ra]-self.f[rb]
                elif sub==25: self.f[rt]=self.f[ra]*self.f[fc]
                else: raise ValueError(f'Unsupported FP {ins:08x}')
                if op==59: self.f[rt]=struct.unpack('>f',struct.pack('>f',self.f[rt]))[0]
            else: raise ValueError(f'Unsupported instruction {ins:08x} at {pc:#x}')
            if result is not None and ins&1 and op in (20,21,23,30):
                v=sext(result,32); self.cr[:4]=[v<0,v>0,v==0,False]
            pc=nxt
        raise ValueError(f'Instruction limit exceeded in {name}')
