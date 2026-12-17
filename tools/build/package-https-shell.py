"""Create a local device-test folder from a successful HTTPS shell build."""
from pathlib import Path
import hashlib,json,shutil,sys
ROOT=Path(__file__).resolve().parents[2]
build=Path(sys.argv[1]).resolve()
report=json.loads((build/'result.json').read_text(encoding='utf-8'))
assert report.get('https') and all(s['exit']==0 for s in report['steps'])
out=build/'device-test';out.mkdir(exist_ok=True)
def copy(source,name):shutil.copy2(source,out/name)
for name in ('XenoWebKitShell.xex','cacert.pem'):
    assert hashlib.sha256((build/name).read_bytes()).hexdigest()==report['artifacts'][name]
    copy(build/name,name)
copy(ROOT/'docs/NETWORKING.md','TEST.md')
copy(ROOT/'third_party/boringssl/LICENSE','BORINGSSL-LICENSE.txt')
copy(ROOT/'third_party/libcxx-xbox/LICENSE.TXT','LIBCXX-LICENSE.txt')
copy(ROOT/'LICENSES.md','LICENSES.md')
copy(build/'https-host-tests.log','host-https-tests.txt')
copy(build/'full-ec-host-tests.log','host-crypto-tests.txt')
manifest=dict(status='local-device-test-not-device-verified',build=str(build),
    files={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in out.iterdir() if p.is_file() and p.name!='manifest.json'},
    caSource='https://curl.se/docs/caextract.html',caSnapshot='Mozilla 2026-09-25 (bundle header)',
    boringsslRevision='5298ef99bf2b2d77600b3bb74dd572027bf495be')
(out/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n',encoding='utf-8')
(ROOT/'out/latest-build.txt').write_text(str(out)+'\n',encoding='utf-8')
print(out)
