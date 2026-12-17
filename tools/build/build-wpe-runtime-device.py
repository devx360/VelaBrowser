"""Build an isolated native libc++ runtime device test; no automatic deployment."""
from pathlib import Path
import os,json,subprocess,sys,hashlib,struct
ROOT=Path(__file__).resolve().parents[2]
OUT=ROOT/'out/wpe-runtime-device'
OUT.mkdir(parents=True,exist_ok=True)
XDK=Path(os.environ.get('XEDK',r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
env=os.environ.copy();env['INCLUDE']=str(XDK/'include/xbox');env['LIB']=str(XDK/'lib/xbox')
checks=[]
def run(name,args):
    args=list(map(str,args));r=subprocess.run(args,cwd=OUT,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    (OUT/(name+'.log')).write_bytes(r.stdout)
    checks.append(dict(name=name,exit=r.returncode,command=args))
    (OUT/'result.json').write_text(json.dumps(dict(status='building-not-device-tested',checks=checks),indent=2)+'\n')
    print(name+': '+str(r.returncode),flush=True)
    if r.returncode: print(r.stdout.decode(errors='replace')[-10000:]);raise SystemExit(r.returncode)
report=json.loads((ROOT/'out/webkit-prerequisites-libcxx20/report.json').read_text())
flags=next(c['command'] for c in report['checks'] if c['name']=='stdlib-thread-use')
flags=flags[:flags.index('-c')]
flags+=['-include',str(ROOT/'platform/xbox360/runtime/c99_api.h')]
objects=[]
for file in ['mutex.cpp','mutex_destructor.cpp','condition_variable.cpp','condition_variable_destructor.cpp','thread.cpp','call_once.cpp','future.cpp','memory.cpp','system_error.cpp','stdexcept.cpp','error_category.cpp']:
    src=ROOT/'third_party/libcxx20-upstream/src'/file;obj=OUT/(file+'.obj')
    run(file,flags+['-D_LIBCPP_BUILDING_LIBRARY','-c',src,'-o',obj]);objects.append(obj)
for src in [ROOT/'tests/wpe_runtime_device.cpp',ROOT/'platform/xbox360/runtime/runtime_support.cpp']:
    obj=OUT/(src.stem+'.obj');run(src.stem,flags+['-c',src,'-o',obj]);objects.append(obj)
for src in [ROOT/'platform/xbox360/runtime/thread_api.cpp',ROOT/'platform/xbox360/runtime/c99_api.cpp',ROOT/'tests/wpe_runtime_main.cpp']:
    obj=OUT/(src.stem+'.obj')
    run(src.stem,[XDK/'bin/win32/cl.exe','/nologo','/c','/O2','/MT','/GS-','/GR-','/W4','/D_XBOX','/DNDEBUG','/D_CRT_SECURE_NO_WARNINGS','/Fo'+str(obj),src]);objects.append(obj)
args=['/NOLOGO','/XEX:NO','/SUBSYSTEM:XBOX','/MACHINE:PPCBE','/BASE:0x82000000','/FIXED','/STACK:262144,262144','/OPT:REF','/OPT:ICF','/OUT:'+str(OUT/'WpeRuntimeTest.exe'),'/MAP:'+str(OUT/'WpeRuntimeTest.map'),*objects,'d3d9.lib','xapilib.lib','xmcore.lib','xboxkrnl.lib']
(OUT/'link.rsp').write_text('\n'.join('"'+str(a)+'"' for a in args))
run('link',[XDK/'bin/win32/link.exe','@'+str(OUT/'link.rsp')])
run('imagexex',[XDK/'bin/win32/imagexex.exe','/config:'+str(ROOT/'platform/xbox360/shell.xex.xml'),'/out:'+str(OUT/'WpeRuntimeTest.xex'),OUT/'WpeRuntimeTest.exe'])
run('headers',[XDK/'bin/win32/imagexex.exe','/dump',OUT/'WpeRuntimeTest.xex'])
run('imports',[XDK/'bin/win32/dumpbin.exe','/imports',OUT/'WpeRuntimeTest.exe'])
assert 'xbdm' not in (OUT/'imports.log').read_text(errors='replace').lower()
pe=(OUT/'WpeRuntimeTest.exe').read_bytes();offset=struct.unpack_from('<I',pe,60)[0]
assert pe[offset:offset+4]==b'PE\0\0' and struct.unpack_from('<H',pe,offset+4)[0]==0x1f2
assert (OUT/'WpeRuntimeTest.xex').read_bytes()[:4]==b'XEX2'
(OUT/'result.json').write_text(json.dumps(dict(status='built-not-device-tested',checks=checks,
    xexSHA256=hashlib.sha256((OUT/'WpeRuntimeTest.xex').read_bytes()).hexdigest(),
    limits='No exceptions/unwinder or complete libc++ port. Null exception_ptr only; fixed 128 exit callbacks.'),indent=2)+'\n')
print('BUILT (not device tested): '+str(OUT/'WpeRuntimeTest.xex'))

