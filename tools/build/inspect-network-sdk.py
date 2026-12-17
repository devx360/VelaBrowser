from pathlib import Path
import os
sdk=Path(os.environ.get('XEDK',r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
keys=('XNetDnsLookup','XNetDnsRelease','XNetStartup','XNetCleanup','SO_SNDTIMEO','SO_RCVTIMEO','XNDNS','XNetRandom','WSAEINPROGRESS','WSAEWOULDBLOCK','select(','getsockopt(')
lines=(sdk/'include/xbox/winsockx.h').read_text(errors='replace').splitlines()
for i,line in enumerate(lines):
    if any(key in line for key in keys):print(i+1,'\n'.join(lines[max(0,i-2):i+10]))
