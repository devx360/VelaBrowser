"""Fetch and verify the exact ICU 74.2 source snapshot used by the Xbox target build."""
from pathlib import Path
import hashlib
import json
import shutil
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'out'
DOWNLOADS = OUT / 'downloads'
ARCHIVE = DOWNLOADS / 'icu4c-74_2-src.tgz'
DEST = OUT / 'icu74-source'
URL = 'https://github.com/unicode-org/icu/releases/download/release-74-2/icu4c-74_2-src.tgz'
# From the ICU 74.2 release SHASUM512 manifest.
SHA512 = 'e6c7876c0f3d756f3a6969cad9a8909e535eeaac352f3a721338b9cbd56864bf7414469d29ec843462997815d2ca9d0dab06d38c37cdd4d8feb28ad04d8781b0'
MAX_BYTES = 64 * 1024 * 1024


def sha512(path: Path) -> str:
    digest = hashlib.sha512()
    with path.open('rb') as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b''):
            digest.update(chunk)
    return digest.hexdigest()


def download() -> None:
    DOWNLOADS.mkdir(parents=True, exist_ok=True)
    if ARCHIVE.is_file() and sha512(ARCHIVE) == SHA512:
        return
    ARCHIVE.unlink(missing_ok=True)
    temporary = ARCHIVE.with_suffix(ARCHIVE.suffix + '.part')
    temporary.unlink(missing_ok=True)
    request = urllib.request.Request(URL, headers={'User-Agent': 'XenoWebKit-ICU74-fetch/1'})
    total = 0
    try:
        with urllib.request.urlopen(request, timeout=90) as response, temporary.open('wb') as output:
            while True:
                chunk = response.read(1024 * 1024)
                if not chunk:
                    break
                total += len(chunk)
                if total > MAX_BYTES:
                    raise RuntimeError('ICU source archive exceeded the 64 MiB safety limit.')
                output.write(chunk)
        actual = sha512(temporary)
        if actual != SHA512:
            raise RuntimeError(f'ICU 74.2 source SHA-512 mismatch: {actual}')
        temporary.replace(ARCHIVE)
    finally:
        temporary.unlink(missing_ok=True)


def safe_extract() -> Path:
    stamp = DEST / 'FETCH.json'
    expected = {
        'version': '74.2',
        'url': URL,
        'sha512': SHA512,
    }
    if stamp.is_file():
        try:
            existing = json.loads(stamp.read_text(encoding='utf-8'))
        except Exception:
            existing = {}
        candidates = list(DEST.glob('*/source/common/unicode/uvernum.h'))
        if all(existing.get(k) == v for k, v in expected.items()) and len(candidates) == 1:
            return candidates[0].parents[3]

    staging = DEST.with_name(DEST.name + '.tmp')
    shutil.rmtree(staging, ignore_errors=True)
    staging.mkdir(parents=True, exist_ok=True)
    with tarfile.open(ARCHIVE, mode='r:gz') as archive:
        # Python 3.12+'s data filter rejects absolute paths, traversal, devices, etc.
        archive.extractall(staging, filter='data')

    candidates = list(staging.glob('*/source/common/unicode/uvernum.h'))
    if len(candidates) != 1:
        raise RuntimeError('ICU archive did not contain exactly one expected source/common tree.')
    source_root = candidates[0].parents[3]
    version_text = candidates[0].read_text(encoding='utf-8', errors='replace')
    if '#define U_ICU_VERSION_MAJOR_NUM 74' not in version_text or '#define U_ICU_VERSION_MINOR_NUM 2' not in version_text:
        raise RuntimeError('Downloaded ICU source is not the pinned 74.2 snapshot.')

    shutil.rmtree(DEST, ignore_errors=True)
    staging.replace(DEST)
    # Re-resolve after moving the directory.
    candidates = list(DEST.glob('*/source/common/unicode/uvernum.h'))
    source_root = candidates[0].parents[3]
    stamp.write_text(json.dumps({**expected, 'sourceRoot': str(source_root)}, indent=2) + '\n', encoding='utf-8')
    return source_root


download()
source_root = safe_extract()
print(source_root)
