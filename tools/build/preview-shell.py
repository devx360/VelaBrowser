"""Rasterize host shell command snapshots for layout QA, not Xbox screenshots."""
from pathlib import Path
import re
import struct
import zlib
import sys

def render(folder):
    source=(Path(__file__).resolve().parents[2]/'platform/xbox360/shell_main.cpp').read_text()
    alphabet=re.search(r'const char alphabet\[\]="([^"]+)"',source)[1]
    patterns=re.findall(r'"([01]{35})"',source)
    assert len(patterns)==len(alphabet), 'Invalid font table'
    glyphs=dict(zip(alphabet,patterns))
    for name in ('home','address','tcp','network-error'):
        data=(folder/(name+'-frame.bin')).read_bytes()
        count,action,overflow=struct.unpack_from('<III',data)
        assert count<=96 and not overflow
        width,height=1280,720
        pixels=bytearray(width*height*3)
        def rect(x,y,w,h,color):
            rgb=bytes(((color>>16)&255,(color>>8)&255,color&255))
            left=max(0,round(x));right=min(width,round(x+w))
            if right<=left:return
            row=rgb*(right-left)
            for yy in range(max(0,round(y)),min(height,round(y+h))):
                offset=(yy*width+left)*3;pixels[offset:offset+len(row)]=row
        for i in range(count):
            kind,color,x,y,w,h,text=struct.unpack_from('<IIffff128s',data,12+i*152)
            if kind==0:rect(x,y,w,h,color)
            else:
                assert kind==1
                for index,c in enumerate(text.split(b'\0',1)[0].decode('ascii').upper()):
                    glyph=glyphs.get(c,glyphs['?'])
                    for row in range(7):
                        for col in range(5):
                            if glyph[row*5+col]=='1':rect(x+(index*6+col)*w,y+row*w,w,w,color)
        def chunk(kind,content):
            return struct.pack('>I',len(content))+kind+content+struct.pack('>I',zlib.crc32(kind+content)&0xffffffff)
        scanlines=b''.join(b'\0'+pixels[y*width*3:(y+1)*width*3] for y in range(height))
        png=b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',width,height,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(scanlines))+chunk(b'IEND',b'')
        (folder/(name+'-preview.png')).write_bytes(png)

if __name__=='__main__':render(Path(sys.argv[1]))
