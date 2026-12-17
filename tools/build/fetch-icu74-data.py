"""Fetch the official ICU 74.2 big-endian data package for the Xbox target."""
from pathlib import Path
import hashlib
import json
import shutil
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[2]
URL = 'https://github.com/unicode-org/icu/releases/download/release-74-2/icu4c-74_2-data-bin-b.zip'
# unicode-org/icu release-74-2/SHASUM512.txt.
SHA512 = '76cc9a684be584ce2bd674b40191975a7506ef14c9c7a08cfe0a09d28c90e49529a2eb01baf698cf27895bec9f8fdf6b76c1d1bd010607fac04be7d12e954e50'
ARCHIVE = ROOT / 'out/downloads/icu4c-74_2-data-bin-b.zip'
DEST = ROOT / 'resources/icu'

def main():
    target = DEST / 'icudt74b.dat'
    stamp = DEST / 'FETCH.json'
    if target.is_file() and stamp.is_file() and (DEST / 'LICENSE.txt').is_file():
        recorded = json.loads(stamp.read_text())
        if (recorded.get('version') == '74.2' and recorded.get('url') == URL
                and recorded.get('archiveSHA512') == SHA512 and recorded.get('endianness') == 'big'
                and recorded.get('bytes') == target.stat().st_size
                and recorded.get('dataSHA256') == hashlib.sha256(target.read_bytes()).hexdigest()):
            print(target, 'verified cached package')
            return
    ARCHIVE.parent.mkdir(parents=True, exist_ok=True)
    if not ARCHIVE.is_file():
        temporary = ARCHIVE.with_suffix('.part')
        with urllib.request.urlopen(URL, timeout=90) as stream, temporary.open('wb') as output:
            while data := stream.read(1024 * 1024):
                output.write(data)
        temporary.replace(ARCHIVE)
    if hashlib.sha512(ARCHIVE.read_bytes()).hexdigest() != SHA512:
        raise SystemExit('ICU big-endian data archive SHA512 mismatch.')
    DEST.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(ARCHIVE) as archive:
        matches = [item for item in archive.infolist() if Path(item.filename).name == target.name]
        if len(matches) != 1 or matches[0].file_size > 64 * 1024 * 1024:
            raise SystemExit('Unexpected ICU data archive contents.')
        data = archive.read(matches[0])
    # UDataInfo: magic DA27, big-endian flag, ASCII charset, UTF-16 size, CmnD.
    if data[2:4] != b'\xda\x27' or data[8:11] != b'\x01\x00\x02' or data[12:16] != b'CmnD':
        raise SystemExit('ICU common-data header does not match PPC big-endian requirements.')
    if target.exists() and target.read_bytes() != data:
        raise SystemExit('Refusing to overwrite a different existing ICU data file.')
    if not target.exists():
        target.write_bytes(data)
    license_source = ROOT / 'out/icu74-source/icu/LICENSE'
    if not license_source.is_file():
        raise SystemExit('Run fetch-icu74.py first so the ICU license accompanies the data.')
    shutil.copyfile(license_source, DEST / 'LICENSE.txt')
    (DEST / 'FETCH.json').write_text(json.dumps({
        'version': '74.2', 'url': URL, 'archiveSHA512': SHA512,
        'dataSHA256': hashlib.sha256(data).hexdigest(), 'bytes': len(data),
        'endianness': 'big', 'icuLicense': 'LICENSE.txt',
    }, indent=2) + '\n', encoding='utf-8')
    print(target, len(data), 'bytes, verified big-endian')

if __name__ == '__main__':
    main()
