"""Exercise the real download adapter and full BoringSSL against local TLS fixtures."""
from pathlib import Path
import concurrent.futures, hashlib, json, os, socket, ssl, subprocess, threading
from datetime import datetime, timedelta, timezone
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.x509.oid import NameOID
ROOT=Path(__file__).resolve().parents[2]
BASE=ROOT/'out/boringssl-full'; SOURCE=ROOT/'third_party/boringssl'; OUT=BASE/'host-https'
OUT.mkdir(exist_ok=True)
vc=Path(os.environ.get('XC_HOST_VC',r'C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional\VC\Tools\MSVC\14.29.30133'))
sdk=Path(os.environ.get('XC_HOST_SDK',ROOT / 'toolchain/host-sdk'))
inc=sdk/'microsoft.windows.sdk.cpp.10.0.22621.3233/c/Include/10.0.22621.0'
lib=sdk/'microsoft.windows.sdk.cpp.x64.10.0.22621.3233/c'
env=os.environ.copy()
env['INCLUDE']=';'.join(map(str,[vc/'include',inc/'ucrt',inc/'shared',inc/'um']))
env['LIB']=';'.join(map(str,[vc/'lib/x64',lib/'ucrt/x64',lib/'um/x64']))
sources=[SOURCE/c['source'] for c in json.loads((BASE/'compile-audit-libcxx.json').read_text())['checks']]
sources += [SOURCE/'crypto/err_data.c',ROOT/'platform/xbox360/network/boringssl_download.c',ROOT/'platform/xbox360/network/http_download.c',ROOT/'tests/boringssl_https_host.c']
tree=hashlib.sha256()
for p in sorted(SOURCE.rglob('*')):
    if p.is_file() and p.suffix in ('.h','.c','.cc','.inc'):tree.update(p.read_bytes())
def compile_one(p):
    name=hashlib.sha256(str(p).encode()).hexdigest()[:16];obj=OUT/(name+'.obj');stamp=OUT/(name+'.cache')
    cmd=[str(vc/'bin/Hostx64/x64/cl.exe'),'/nologo','/O2','/Gy','/DXC_P256_PORTABLE_TEST','/DWIN32_LEAN_AND_MEAN','/DNOMINMAX','/DOPENSSL_NO_ASM','/DBORINGSSL_NO_CXX','/D_CRT_SECURE_NO_WARNINGS',
         '/I'+str(SOURCE/'include'),'/I'+str(SOURCE),'/c',str(p),'/Fo'+str(obj)]
    cmd += ['/TP','/std:c++14','/EHsc','/UBORINGSSL_NO_CXX'] if p.suffix=='.cc' else ['/TC','/std:c11']
    key=hashlib.sha256(tree.digest()+p.read_bytes()+str(cmd).encode()).hexdigest()
    if obj.exists() and stamp.exists() and stamp.read_text()==key:return obj
    r=subprocess.run(cmd,env=env,cwd=OUT,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    (OUT/(name+'.log')).write_bytes(r.stdout)
    if r.returncode:raise RuntimeError(str(p)+'\n'+r.stdout.decode(errors='replace'))
    stamp.write_text(key);return obj
with concurrent.futures.ThreadPoolExecutor(max_workers=min(20,os.cpu_count() or 1)) as pool:objects=list(pool.map(compile_one,sources))
print('Full host crypto + SSL + adapter compiled',flush=True)
args=['/NOLOGO','/OPT:REF','/OUT:'+str(OUT/'https.exe'),*map(str,objects),'ws2_32.lib','advapi32.lib']
(OUT/'link.rsp').write_text('\n'.join('"'+s+'"' for s in args))
r=subprocess.run([vc/'bin/Hostx64/x64/link.exe','@'+str(OUT/'link.rsp')],env=env,cwd=OUT,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
(OUT/'link.log').write_bytes(r.stdout)
if r.returncode:raise RuntimeError(r.stdout.decode(errors='replace'))
now=datetime.now(timezone.utc)
def name(s):return x509.Name([x509.NameAttribute(NameOID.COMMON_NAME,s)])
def root(label):
    key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
    cert=x509.CertificateBuilder().subject_name(name(label)).issuer_name(name(label)).public_key(key.public_key()).serial_number(x509.random_serial_number()).not_valid_before(now-timedelta(days=2)).not_valid_after(now+timedelta(days=30)).add_extension(x509.BasicConstraints(ca=True,path_length=None),critical=True).sign(key,hashes.SHA256())
    return key,cert
ca_key,ca=root('Test root');other_key,other=root('Untrusted root')
(OUT/'ca.pem').write_bytes(ca.public_bytes(serialization.Encoding.PEM))
def leaf(label,host,expired=False,unknown=False):
    key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
    issuer,ik=(other,other_key) if unknown else (ca,ca_key)
    cert=x509.CertificateBuilder().subject_name(name(host)).issuer_name(issuer.subject).public_key(key.public_key()).serial_number(x509.random_serial_number()).not_valid_before(now-timedelta(days=2)).not_valid_after(now+timedelta(days=-1 if expired else 5)).add_extension(x509.SubjectAlternativeName([x509.DNSName(host)]),False).sign(ik,hashes.SHA256())
    (OUT/(label+'.pem')).write_bytes(cert.public_bytes(serialization.Encoding.PEM))
    (OUT/(label+'.key')).write_bytes(key.private_bytes(serialization.Encoding.PEM,serialization.PrivateFormat.PKCS8,serialization.NoEncryption()))
for label,host,expired,unknown in [('valid','localhost',False,False),('wrong','other.example',False,False),('expired','localhost',True,False),('unknown','localhost',False,True)]:leaf(label,host,expired,unknown)
cases=[('valid12','valid',b'Content-Length: 5\r\n',b'hello',True,ssl.TLSVersion.TLSv1_2),
 ('valid13','valid',b'Content-Length: 5\r\n',b'hello',True,ssl.TLSVersion.TLSv1_3),
 ('chunked','valid',b'Transfer-Encoding: chunked\r\n',b'2\r\nhe\r\n3\r\nllo\r\n0\r\n\r\n',True,None),
 ('truncated','valid',b'Content-Length: 20\r\n',b'hello',False,None),
 ('ambiguous','valid',b'Content-Length: 5\r\nTransfer-Encoding: chunked\r\n',b'hello',False,None),
 ('oversize','valid',b'Content-Length: 3000000\r\n',b'hello',False,None),
 ('gzip','valid',b'Content-Encoding: gzip\r\nContent-Length: 5\r\n',b'hello',False,None)]
cases += [(label,label,b'Content-Length: 5\r\n',b'hello',False,None) for label in ('wrong','expired','unknown')]
results=[]
for label,cert,headers,body,expected,version in cases:
    context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);context.load_cert_chain(OUT/(cert+'.pem'),OUT/(cert+'.key'))
    if version:context.minimum_version=context.maximum_version=version
    listener=socket.socket();listener.bind(('127.0.0.1',0));listener.listen();listener.settimeout(15)
    port=listener.getsockname()[1];observed={'request':False}
    def serve():
        try:
            raw,_=listener.accept();raw.settimeout(10)
            with context.wrap_socket(raw,server_side=True) as stream:
                request=b''
                while b'\r\n\r\n' not in request:request+=stream.recv(4096)
                observed['request']=True
                stream.sendall(b'HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n'+headers+b'\r\n'+body)
        except (ssl.SSLError,OSError) as e:observed['serverError']=str(e)
        finally:listener.close()
    thread=threading.Thread(target=serve,daemon=True);thread.start()
    output=OUT/(label+'.html');output.unlink(missing_ok=True)
    r=subprocess.run([OUT/'https.exe',str(port),str(OUT/'ca.pem'),str(output)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=20)
    thread.join(16);(OUT/(label+'.log')).write_bytes(r.stdout)
    passed=(r.returncode==0)==expected and (not expected or output.read_bytes()==b'hello')
    if cert!='valid':passed=passed and not observed['request'] and b'ssl=1 ' in r.stdout and b'verify=0 ' not in r.stdout
    else:passed=passed and observed['request'] and b'TLS verified' in r.stdout
    results.append(dict(case=label,passed=passed,exit=r.returncode,**observed));print(label+': '+str(passed),flush=True)
(OUT/'result.json').write_text(json.dumps(dict(status='host-only',tests=results),indent=2))
raise SystemExit(not all(c['passed'] for c in results))
