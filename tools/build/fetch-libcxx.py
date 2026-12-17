"""Fetch the legacy HTTPS pinned open-source libc++ into ignored dependencies."""
from pathlib import Path
import hashlib
import io
import json
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
PIN = 'd9040c75cfea5928c804ab7c235fed06a63f743a'
URL = ('https://chromium.googlesource.com/external/github.com/llvm/'
       'llvm-project/libcxx.git/+archive/' + PIN + '.tar.gz')
dest = ROOT / 'third_party/libcxx-upstream'
if dest.exists():
    if not (dest / 'FETCH.json').is_file():
        raise SystemExit('Incomplete destination; inspect before retrying: ' + str(dest))
else:
    with urllib.request.urlopen(URL, timeout=60) as response:
        data = response.read(40 * 1024 * 1024 + 1)
    if len(data) > 40 * 1024 * 1024:
        raise SystemExit('Archive exceeds limit')
    with tarfile.open(fileobj=io.BytesIO(data), mode='r:gz') as archive:
        # libc++ ships deliberately broken symlinks as filesystem test data.
        # They are not build inputs; do not materialize any archive links.
        members = [m for m in archive.getmembers() if not (m.issym() or m.islnk())]
        for member in members:
            name = Path(member.name)
            if (name.is_absolute() or name.drive or '..' in name.parts or
                    not (member.isfile() or member.isdir())):
                raise SystemExit('Unsafe or unsupported archive member: ' + member.name)
        for member in members:
            path = dest / member.name
            if member.isdir():
                path.mkdir(parents=True, exist_ok=True)
            else:
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(archive.extractfile(member).read())
    (dest / 'FETCH.json').write_text(json.dumps(dict(revision=PIN, url=URL,
        archiveSha256=hashlib.sha256(data).hexdigest()), indent=2) + '\n', encoding='utf-8')
print(dest)
