"""Fetch the LLVM 20.1.5 C++ ABI sources used by ICU's real RTTI operations.

SHA256 pins the official release archive observed during initial integration;
it is a reproducibility check, not a claim of detached-signature verification.
"""
from pathlib import Path
import hashlib
import json
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
URL = 'https://github.com/llvm/llvm-project/releases/download/llvmorg-20.1.5/libcxxabi-20.1.5.src.tar.xz'
SHA256 = 'cb9f20e6779a5ab7881b049469504a7da44aada6e9dc72c85dd68fc9c6430b57'
SOURCE = ROOT / 'third_party/libcxxabi20-upstream'
ARCHIVE = ROOT / 'out/downloads/libcxxabi-20.1.5.src.tar.xz'

def main():
    expected = {'version': '20.1.5', 'url': URL, 'sha256': SHA256}
    stamp = SOURCE / 'FETCH.json'
    if stamp.is_file():
        if json.loads(stamp.read_text()) != expected:
            raise SystemExit('Existing libc++abi source provenance does not match the pinned release.')
        if not (SOURCE / 'src/private_typeinfo.cpp').is_file():
            raise SystemExit('Existing libc++abi source is incomplete.')
        print(SOURCE)
        return
    ARCHIVE.parent.mkdir(parents=True, exist_ok=True)
    if not ARCHIVE.is_file():
        temporary = ARCHIVE.with_suffix('.part')
        with urllib.request.urlopen(URL, timeout=60) as stream, temporary.open('wb') as output:
            while data := stream.read(1024 * 1024):
                output.write(data)
        temporary.replace(ARCHIVE)
    if hashlib.sha256(ARCHIVE.read_bytes()).hexdigest() != SHA256:
        raise SystemExit('libc++abi release archive SHA256 mismatch.')
    if SOURCE.exists():
        raise SystemExit('Refusing to overwrite an existing unverified libc++abi source directory.')
    SOURCE.mkdir()
    with tarfile.open(ARCHIVE) as archive:
        for member in archive.getmembers():
            parts = Path(member.name).parts
            if len(parts) < 2:
                continue
            member.name = str(Path(*parts[1:]))
            archive.extract(member, SOURCE, filter='data')
    if not (SOURCE / 'LICENSE.TXT').is_file() or not (SOURCE / 'src/private_typeinfo.cpp').is_file():
        raise SystemExit('Incomplete libc++abi archive.')
    stamp.write_text(json.dumps(expected, indent=2) + '\n', encoding='utf-8')
    print(SOURCE)

if __name__ == '__main__':
    main()
