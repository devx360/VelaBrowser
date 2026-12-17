"""Build the separate native shell. All generated artifacts stay under out/.

No deployment; XDK and the LLVM installation remain external dependencies.
"""
import argparse
from datetime import datetime
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import shutil
import sys

ROOT = Path(__file__).resolve().parents[2]

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    sys.stdout.reconfigure(errors='replace')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--https',action='store_true',help='Full BoringSSL certificate-verified HTML download.')
    p.add_argument('--xdk',type=Path,default=Path(os.environ.get('XEDK',r'C:\Program Files (x86)\Microsoft Xbox 360 SDK')))
    p.add_argument('--toolchain',type=Path,default=Path(os.environ.get('XC_TOOLCHAIN',ROOT / 'toolchain/build-msvc-clean/bin')))
    p.add_argument('--host-vc',type=Path,default=Path(os.environ.get('XC_HOST_VC',r'C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional\VC\Tools\MSVC\14.29.30133')))
    p.add_argument('--host-sdk',type=Path,default=Path(os.environ.get('XC_HOST_SDK',ROOT / 'toolchain/host-sdk')))
    a=p.parse_args()
    os.environ.update(XEDK=str(a.xdk),XC_TOOLCHAIN=str(a.toolchain),XC_HOST_VC=str(a.host_vc),XC_HOST_SDK=str(a.host_sdk))
    out=ROOT/'out'/('shell-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f'))
    out.mkdir(parents=True)
    env=os.environ.copy();env['XEDK']=str(a.xdk)
    env['INCLUDE']=str(a.xdk/'include/xbox');env['LIB']=str(a.xdk/'lib/xbox')
    logs=[]
    def run(args,name,custom_env=None):
        args=[str(v) for v in args]
        print(name+': running',flush=True)
        if not Path(args[0]).is_absolute():
            search=next((value for key,value in (custom_env or env).items() if key.lower()=='path'),'')
            args[0]=shutil.which(args[0],path=search) or args[0]
        result=subprocess.run(args,cwd=out,env=custom_env or env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        (out/(name+'.log')).write_bytes(result.stdout)
        logs.append(dict(step=name,argv=args,exit=result.returncode))
        print(name+': '+str(result.returncode),flush=True)
        if result.returncode:
            print(result.stdout.decode(errors='replace'))
            raise RuntimeError('Failed '+name+'; '+str(out))
        return result.stdout
    clang=a.toolchain/'clang.exe';xcl=a.xdk/'bin/win32/cl.exe'
    for file in (clang,xcl,a.host_vc/'bin/Hostx64/x64/cl.exe'):
        if not file.is_file():raise FileNotFoundError(file)
    hostenv=os.environ.copy()
    sdk=a.host_sdk/'microsoft.windows.sdk.cpp.10.0.22621.3233/c'
    sdklib=a.host_sdk/'microsoft.windows.sdk.cpp.x64.10.0.22621.3233/c'
    hostenv['PATH']=str(a.host_vc/'bin/Hostx64/x64')+';'+os.environ.get('PATH','')
    hostenv['INCLUDE']=';'.join(str(v) for v in (a.host_vc/'include',sdk/'Include/10.0.22621.0/ucrt',sdk/'Include/10.0.22621.0/shared',sdk/'Include/10.0.22621.0/um'))
    hostenv['LIB']=';'.join(str(v) for v in (a.host_vc/'lib/x64',sdklib/'um/x64',sdklib/'ucrt/x64'))
    core=ROOT/'shell/browser_ui/shell_core.cpp'
    extra_objects=[];platform_defines=[]
    if a.https:
        run([sys.executable,ROOT/'tools/build/test-boringssl-full-ec.py'],'full-ec-host-tests',hostenv)
        run([sys.executable,ROOT/'tools/build/test-boringssl-https.py'],'https-host-tests',hostenv)
        run([sys.executable,ROOT/'tools/build/link-boringssl-full.py'],'full-boringssl-link-check',hostenv)
        base=ROOT/'out/boringssl-full'
        # The successful link probe lists the precise upstream objects and bridges.
        arguments=(base/'link-probe/link.rsp').read_text(encoding='utf-8').splitlines()
        extra_objects=[Path(s.strip('"')) for s in arguments if s.strip('"').endswith('.obj')
                       and Path(s.strip('"')).parent!=base/'link-probe']
        audit=json.loads((base/'compile-audit-libcxx.json').read_text(encoding='utf-8'))
        command=next(c['command'] for c in audit['checks'] if c['source']=='crypto/mem.c')
        for name in ('http_download','boringssl_download'):
            obj=out/(name+'.obj')
            run(command[:command.index('-c')]+['-c',ROOT/('platform/xbox360/network/'+name+'.c'),'-o',obj],name)
            extra_objects.append(obj)
        platform_defines.append('/DXC_ENABLE_BORINGSSL_HTTPS')
        obj=out/'full-crypto-gate.obj'
        run(command[:command.index('-c')]+['-DXC_FULL_DEVICE_GATE','-I'+str(base/'host-ec'),
            '-c',ROOT/'tests/boringssl_full_ec_test.c','-o',obj],'full-crypto-gate')
        extra_objects.append(obj)
        shutil.copy2(ROOT/'resources/certs/cacert.pem',out/'cacert.pem')
    run(['cl.exe','/nologo','/EHsc','/std:c++14','/W4',core,ROOT/'tests/shell_core_test.cpp','/Fe:'+str(out/'shell-tests.exe')], 'host-compile',hostenv)
    run([out/'shell-tests.exe'],'host-tests',hostenv)
    transport=ROOT/'platform/xbox360/network/transport.cpp'
    run(['cl.exe','/nologo','/EHsc','/std:c++14','/W4',transport,ROOT/'tests/network_transport_test.cpp','/Fe:'+str(out/'network-tests.exe')],'network-host-compile',hostenv)
    run([out/'network-tests.exe'],'network-host-tests',hostenv)
    run([sys.executable,ROOT/'tools/build/preview-shell.py',out],'layout-preview',hostenv)
    run([clang,'--config='+str(ROOT/'tools/build/xbox360-clang.cfg'),'-std=c++14','-O2',
         '-Wall','-Wextra','-Werror','-nostdinc','-mllvm','-verify-machineinstrs','-c',core,'-o',out/'shell-core.obj'],'clang-core')
    run([clang,'--config='+str(ROOT/'tools/build/xbox360-clang.cfg'),'-std=c++14','-O2',
         '-Wall','-Wextra','-Werror','-nostdinc','-mllvm','-verify-machineinstrs','-c',transport,'-o',out/'network-core.obj'],'clang-network')
    run([xcl,'/nologo','/c','/O2','/MT','/GS-','/GR-','/W4','/D_XBOX','/DNDEBUG','/D_CRT_SECURE_NO_WARNINGS',
         '/Fo'+str(out/'shell-platform.obj'),ROOT/'platform/xbox360/shell_main.cpp'],'xdk-platform')
    run([xcl,'/nologo','/c','/O2','/MT','/GS-','/GR-','/W4','/D_XBOX','/DNDEBUG','/D_CRT_SECURE_NO_WARNINGS',
         *platform_defines,'/Fo'+str(out/'xnet-backend.obj'),ROOT/'platform/xbox360/network/xnet_backend.cpp'],'xdk-network')
    libs=['d3d9.lib','d3dx9.lib','xgraphics.lib','xapilib.lib','xmcore.lib','xboxkrnl.lib','xnet.lib']
    link_args=['/NOLOGO','/XEX:NO','/SUBSYSTEM:XBOX','/MACHINE:PPCBE',
         '/BASE:0x82000000','/FIXED','/STACK:262144,262144','/OPT:REF','/OPT:ICF',
         '/OUT:'+str(out/'XenoWebKitShell.exe'),'/MAP:'+str(out/'XenoWebKitShell.map'),
         out/'shell-core.obj',out/'shell-platform.obj',out/'network-core.obj',out/'xnet-backend.obj',*extra_objects,*libs]
    response=out/'link.rsp'
    response.write_text('\n'.join('"'+str(v)+'"' for v in link_args),encoding='utf-8')
    run([a.xdk/'bin/win32/link.exe','@'+str(response)],'link')
    image_config=ROOT/'platform/xbox360/shell.xex.xml'
    run([a.xdk/'bin/win32/imagexex.exe','/config:'+str(image_config),'/out:'+str(out/'XenoWebKitShell.xex'),out/'XenoWebKitShell.exe'],'imagexex')
    run([a.xdk/'bin/win32/imagexex.exe','/dump',out/'XenoWebKitShell.xex'],'xex-headers')
    run([a.toolchain/'llvm-readobj.exe','--file-headers','--symbols','--relocations',out/'shell-core.obj'],'core-object')
    run([a.toolchain/'llvm-objdump.exe','-d',out/'shell-core.obj'],'core-disassembly')
    run([a.xdk/'bin/win32/dumpbin.exe','/headers',out/'XenoWebKitShell.exe'],'image-headers')
    imports=run([a.xdk/'bin/win32/dumpbin.exe','/imports',out/'XenoWebKitShell.exe'],'image-imports').decode(errors='replace')
    assert 'xbdm' not in imports.lower(), 'Unexpected debug monitor dependency'
    data=(out/'XenoWebKitShell.exe').read_bytes();pe=struct.unpack_from('<I',data,60)[0]
    assert data[pe:pe+4]==b'PE\0\0'
    machine=struct.unpack_from('<H',data,pe+4)[0];optional=pe+24
    assert machine==0x1f2 and struct.unpack_from('<H',data,optional)[0]==0x10b
    reserve,commit=struct.unpack_from('<II',data,optional+72)
    assert reserve==262144 and commit==262144
    xex=(out/'XenoWebKitShell.xex').read_bytes()
    assert xex[:4]==b'XEX2'
    header_count=struct.unpack_from('>I',xex,20)[0]
    assert 24+header_count*8<=len(xex)
    headers=dict(struct.unpack_from('>II',xex,24+i*8) for i in range(header_count))
    privileges=headers.get(0x30000,0)
    assert privileges&(1<<6), 'Missing external socket privilege 6 in packaged XEX'
    report=dict(status='built-not-device-tested',https=a.https,output=str(out),machine=hex(machine),stackReserve=reserve,
        stackCommit=commit,compilerSha256=digest(clang),steps=logs,xexPrivileges=hex(privileges),
        sourceHashes={str(f.relative_to(ROOT)):digest(f) for f in (core,transport,ROOT/'platform/xbox360/network/transport.h',ROOT/'platform/xbox360/network/xnet_backend.cpp',ROOT/'platform/xbox360/network/xnet_backend.h',ROOT/'platform/xbox360/network/xam_network.h',ROOT/'shell/browser_ui/shell_abi.h',ROOT/'platform/xbox360/shell_main.cpp',ROOT/'tools/build/xbox360-clang.cfg',ROOT/'tests/shell_core_test.cpp',ROOT/'tests/network_transport_test.cpp',Path(__file__))},
        imageConfigSha256=digest(image_config),artifacts={f.name:digest(f) for f in out.iterdir() if f.is_file()})
    (out/'result.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print('OUTPUT: '+str(out/'XenoWebKitShell.xex'))
    print('Not deployed or tested on Xbox hardware.')
    if a.https:
        subprocess.run([sys.executable,ROOT/'tools/build/package-https-shell.py',out],check=True)

if __name__=='__main__':main()
