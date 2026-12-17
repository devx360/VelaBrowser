"""Recreate Xbox sources from pinned upstream and a reviewable patch."""
from pathlib import Path
import hashlib,json,shutil,subprocess
ROOT=Path(__file__).resolve().parents[2]
UPSTREAM=ROOT/'third_party/boringssl-upstream'
STAGE=ROOT/'third_party/boringssl'
PATCH=ROOT/'patches/boringssl/xbox360.patch'
PIN='5298ef99bf2b2d77600b3bb74dd572027bf495be'
expected=json.loads((ROOT/'patches/boringssl/source-hashes.json').read_text(encoding='utf-8'))
if json.loads((UPSTREAM/'FETCH.json').read_text())['revision']!=PIN:
    raise SystemExit('Wrong upstream revision')
def digest(path):return hashlib.sha256(path.read_text(encoding='utf-8').encode()).hexdigest()
for name,value in expected['sourceHashes'].items():
    if digest(UPSTREAM/name)!=value['upstream']:raise SystemExit('Modified upstream: '+name)
shutil.copytree(UPSTREAM,STAGE,dirs_exist_ok=True)
for name in expected['sourceHashes']:
    path=STAGE/name
    path.write_text(path.read_text(encoding='utf-8'),encoding='utf-8',newline='\n')
patch_bytes=PATCH.read_text(encoding='utf-8').encode()
subprocess.run(['git','apply','--check','-'],input=patch_bytes,cwd=STAGE,check=True)
subprocess.run(['git','apply','-'],input=patch_bytes,cwd=STAGE,check=True)
for name,value in expected['sourceHashes'].items():
    if digest(STAGE/name)!=value['staged']:raise SystemExit('Patch result mismatch: '+name)
print('Prepared pinned BoringSSL + verified Xbox patch: '+str(STAGE))
