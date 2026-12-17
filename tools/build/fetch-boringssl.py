"""Fetch the pinned BoringSSL revision into ignored local build dependencies."""
from pathlib import Path
import hashlib
import io
import json
import tarfile
import urllib.request

PIN='5298ef99bf2b2d77600b3bb74dd572027bf495be'
ROOT=Path(__file__).resolve().parents[2]
dest=ROOT/'third_party/boringssl-upstream'
url='https://codeload.github.com/google/boringssl/tar.gz/'+PIN
if dest.exists():
    if not (dest/'FETCH.json').is_file():raise SystemExit('Incomplete destination; inspect without overwriting: '+str(dest))
    print(dest)
else:
    with urllib.request.urlopen(url,timeout=60) as response:data=response.read(100*1024*1024+1)
    if len(data)>100*1024*1024:raise SystemExit('Archive exceeds limit')
    with tarfile.open(fileobj=io.BytesIO(data),mode='r:gz') as archive:
        members=archive.getmembers()
        prefix='boringssl-'+PIN+'/'
        for member in members:
            if member.name==prefix[:-1]:continue
            if not member.name.startswith(prefix) or member.issym() or member.islnk():raise SystemExit('Unexpected archive member')
            relative=Path(member.name[len(prefix):])
            if relative.is_absolute() or relative.drive or '..' in relative.parts:raise SystemExit('Unsafe archive path')
        dest.mkdir(parents=True)
        for member in members:
            if member.name==prefix[:-1]:continue
            path=dest/member.name[len(prefix):]
            if member.isdir():path.mkdir(parents=True,exist_ok=True)
            elif member.isfile():
                path.parent.mkdir(parents=True,exist_ok=True)
                path.write_bytes(archive.extractfile(member).read())
            else:raise SystemExit('Unsupported archive member')
    (dest/'FETCH.json').write_text(json.dumps(dict(revision=PIN,url=url,archiveSha256=hashlib.sha256(data).hexdigest()),indent=2)+'\n')
    print(dest)
