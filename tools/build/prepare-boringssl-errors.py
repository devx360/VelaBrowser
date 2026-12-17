"""Validate the retained error table against every pinned .errordata.

Reuse the open-source generated file only when the entire decoded mapping
matches the pinned BoringSSL inputs; no Go installation or stub error table.
"""
from pathlib import Path
import hashlib
import json
import re
import shutil

ROOT = Path(__file__).resolve().parents[2]
source = ROOT / 'third_party/boringssl'
generated = ROOT / 'resources/boringssl/err_data.c'
provenance = json.loads((generated.parent / 'SOURCE.json').read_text(encoding='utf-8'))
if hashlib.sha256(generated.read_bytes()).hexdigest() != provenance['sha256']:
    raise RuntimeError('Retained BoringSSL error table hash mismatch')
text = generated.read_text(encoding='utf-8')
generator = (source / 'crypto/err/err_data_generate.go').read_text(encoding='utf-8')
names_block = re.search(r'var libraryNames = \[\]string\{(.*?)\n\}', generator, re.S)[1]
numbers = {name: i + 1 for i, name in enumerate(re.findall(r'"([A-Z0-9_]+)"', names_block))}
expected = {}
for path in sorted((source / 'crypto/err').glob('*.errordata')):
    for line in path.read_text(encoding='utf-8').splitlines():
        if line:
            lib, reason, name = line.split(',')
            key = (numbers[lib], int(reason))
            if key in expected:
                raise RuntimeError('Duplicate pinned error key: ' + str(key))
            expected[key] = name
values_block = re.search(r'kOpenSSLReasonValues\[\] = \{(.*?)\};', text, re.S)[1]
values = [int(v, 16) for v in re.findall(r'0x[0-9a-fA-F]+', values_block)]
strings_block = re.search(r'kOpenSSLReasonStringData\[\] =\s*(.*?);', text, re.S)[1]
strings = ''.join(bytes(v, 'ascii').decode('unicode_escape')
                  for v in re.findall(r'"([^"\n]*)"', strings_block))
actual = {}
for value in values:
    key = (value >> 26, (value >> 15) & 2047)
    offset = value & 32767
    if key in actual or offset >= len(strings):
        raise RuntimeError('Malformed generated error table')
    actual[key] = strings[offset:strings.index('\0', offset)]
if actual != expected:
    raise RuntimeError('Generated error table does not match pinned BoringSSL')
shutil.copy2(generated, source / 'crypto/err_data.c')
(source / 'error-table.json').write_text(json.dumps(dict(
    source=str(generated), sha256=hashlib.sha256(generated.read_bytes()).hexdigest(),
    validatedEntries=len(expected)), indent=2) + '\n', encoding='utf-8')
print('Validated and staged %d real BoringSSL error entries.' % len(expected))
