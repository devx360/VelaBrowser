"""Read one local CHM topic through Windows URLMon; do not redistribute SDK docs."""
import ctypes as c
import os
import re
from pathlib import Path
import sys
from html import unescape

sdk = Path(os.environ.get('XEDK', r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
topic = sys.argv[1] if len(sys.argv) > 1 else 'xbox_xnetrandom_xsnl.htm'
url = 'ms-its:' + str(sdk / 'doc/1033/xbox360sdk.chm') + '::/' + topic
ole = c.OleDLL('ole32')
ole.CoInitialize(None)
stream = c.c_void_p()
urlmon = c.WinDLL('urlmon')
fn = urlmon.URLOpenBlockingStreamW
fn.argtypes = [c.c_void_p, c.c_wchar_p, c.POINTER(c.c_void_p), c.c_uint32, c.c_void_p]
fn.restype = c.c_long
hr = fn(None, url, c.byref(stream), 0, None)
if hr < 0:
    raise SystemExit('URLMon could not read local topic: 0x%08x' % (hr & 0xffffffff))
vtable = c.cast(stream, c.POINTER(c.POINTER(c.c_void_p))).contents
read = c.WINFUNCTYPE(c.c_long, c.c_void_p, c.c_void_p, c.c_uint32, c.POINTER(c.c_uint32))(vtable[3])
release = c.WINFUNCTYPE(c.c_uint32, c.c_void_p)(vtable[2])
data = bytearray()
try:
    while len(data) < 2 * 1024 * 1024:
        buf = c.create_string_buffer(8192)
        count = c.c_uint32()
        hr = read(stream, buf, len(buf), c.byref(count))
        if hr < 0: raise RuntimeError('IStream read failed')
        data.extend(buf.raw[:count.value])
        if not count.value: break
finally:
    release(stream)
    ole.CoUninitialize()
text = data.decode('utf-8', errors='replace')
text = re.sub(r'<(script|style)\b.*?</\1>', '', text, flags=re.S | re.I)
print(unescape(re.sub(r'<[^>]+>', ' ', text)))
