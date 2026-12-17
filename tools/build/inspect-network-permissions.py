"""Historical SDK/network permission inspection, not a current build gate.

The old XEX path is deliberately preserved as historical evidence. Current
builds validate privileges in build-shell.py; see docs/NETWORKING.md.
Do not copy SDK files.
"""
from pathlib import Path
import os
import subprocess
import struct
sdk=Path(os.environ.get('XEDK',r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
help_result=subprocess.run([str(sdk/'bin/win32/imagexex.exe'),'/?'],stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
print(help_result.stdout.decode(errors='replace'))
old=Path(__file__).resolve().parents[2]/'out/shell-20261009-140145-038597/XenoChromiumShell.xex'
if old.exists():
    data=old.read_bytes();count=struct.unpack_from('>I',data,20)[0]
    headers=dict(struct.unpack_from('>II',data,24+8*i) for i in range(count))
    print('OLD XEX HEADER 0x30000:',hex(headers.get(0x30000,0)), 'PRIVILEGE 6:',bool(headers.get(0x30000,0)&(1<<6)))
for root in (sdk/'bin',sdk/'Source/Samples'):
    for file in root.rglob('*'):
        if file.suffix.lower() not in ('.xml','.xsd','.ini'):continue
        lines=file.read_text(errors='replace').splitlines()
        for i,line in enumerate(lines):
            if any(s in line.lower() for s in ('insecure','privilege','networkaccess')):
                print(str(file),i+1,'\n'.join(lines[max(0,i-2):i+4]))
lines=(sdk/'include/xbox/winsockx.h').read_text(errors='replace').splitlines()
for i,line in enumerate(lines):
    if any(s in line for s in ('XNET_GET_XNADDR','XNetGetTitleXnAddr','XNetGetEthernetLinkStatus','WSAEHOSTUNREACH')):
        print('winsockx.h',i+1,line)
