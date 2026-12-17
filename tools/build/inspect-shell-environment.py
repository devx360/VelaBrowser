"""Read-only local SDK/reference inspection for the shell bring-up."""
from pathlib import Path
import os

sdk = Path(os.environ.get('XEDK', r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
for name in ('winbase.h', 'xbox.h'):
    lines = (sdk / 'include/xbox' / name).read_text(errors='replace').splitlines()
    for index, line in enumerate(lines):
        if any(key in line for key in ('GlobalMemoryStatus', 'XCancelOverlapped', 'XShowKeyboardUI', 'XGetOverlappedResult')):
            print(name, index + 1, '\n'.join(lines[max(0,index-3):index+12]))
print('LIBRARIES', [p.name for p in (sdk/'lib/xbox').glob('*.lib')])
print('PYTHON READY')
