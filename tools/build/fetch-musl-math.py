"""Fetch pinned upstream musl math sources; never replace the Xbox CRT/OS."""
from pathlib import Path
import hashlib
import json
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
URL = 'https://musl.libc.org/releases/musl-1.2.5.tar.gz'
SHA256 = 'a9a118bbe84d8764da0ea0d28b3ab3fae8477fc7e4085d90102b8596fc7c75e4'
SOURCE = ROOT / 'third_party/musl-math'
ARCHIVE = ROOT / 'out/downloads/musl-1.2.5.tar.gz'

def main():
    stamp = SOURCE / 'FETCH.json'
    expected = {'version': '1.2.5', 'url': URL, 'sha256': SHA256}
    if stamp.is_file():
        if json.loads(stamp.read_text()) != expected:
            raise SystemExit('Existing musl math provenance differs.')
        return
    ARCHIVE.parent.mkdir(parents=True, exist_ok=True)
    if not ARCHIVE.exists():
        with urllib.request.urlopen(URL, timeout=60) as stream:
            ARCHIVE.write_bytes(stream.read())
    if hashlib.sha256(ARCHIVE.read_bytes()).hexdigest() != SHA256:
        raise SystemExit('musl archive SHA256 mismatch')
    if SOURCE.exists():
        raise SystemExit('Refusing to overwrite an unverified source directory')
    SOURCE.mkdir()
    exact = {'COPYRIGHT', 'src/internal/libm.h', 'include/math.h', 'include/features.h', 'arch/generic/fp_arch.h'}
    with tarfile.open(ARCHIVE) as archive:
        for member in archive.getmembers():
            relative = Path(*Path(member.name).parts[1:])
            name = relative.as_posix()
            if not member.isfile() or not (name in exact or (relative.parent.as_posix() == 'src/math' and relative.suffix in ('.c', '.h'))):
                continue
            target = SOURCE / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(archive.extractfile(member).read())
    stamp.write_text(json.dumps(expected, indent=2) + '\n', encoding='utf-8')
    print(SOURCE)

if __name__ == '__main__':
    main()
