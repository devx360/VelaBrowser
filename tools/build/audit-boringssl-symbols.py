"""Inventory unresolved external symbols in compiled PPC crypto/SSL objects.

Not a link test: CRT/import libraries, weak resolution and reachability are
not evaluated here. Consume successful audit records, never glob stale objs.
"""
from pathlib import Path
import concurrent.futures
import json
import os
import re
import subprocess

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'out/boringssl-full'
readobj = Path(os.environ.get('XC_TOOLCHAIN', ROOT / 'toolchain/build-msvc-clean/bin')) / 'llvm-readobj.exe'
reports = [OUT / 'compile-audit-libcxx.json']
reports += list(OUT.glob('compile-audit-libcxx-*.json'))
reports += list(OUT.glob('compile-audit-*.json'))
chosen = {}
for report in sorted(set(reports), key=lambda p: p.stat().st_mtime):
    data = json.loads(report.read_text(encoding='utf-8'))
    for check in data['checks']:
        if check['exit'] == 0 and check.get('object'):
            chosen[check['source']] = check['object']


def symbols(item):
    source, obj = item
    data = subprocess.check_output([readobj, '--symbols', obj], text=True)
    result = []
    for block in data.split('  Symbol {')[1:]:
        name = re.search(r'^    Name: (.+)$', block, re.M)
        section = re.search(r'^    Section: (.+)$', block, re.M)
        if name and section and 'StorageClass: External (0x2)' in block:
            result.append((name[1], section[1].startswith('IMAGE_SYM_UNDEFINED'), source))
    return result


defined, references = {}, {}
with concurrent.futures.ThreadPoolExecutor(max_workers=20) as pool:
    for group in pool.map(symbols, chosen.items()):
        for name, undefined, source in group:
            target = references if undefined else defined
            target.setdefault(name, []).append(source)
missing = {name: references[name] for name in sorted(references) if name not in defined}
result = dict(status='symbol-inventory-not-link', objects=len(chosen),
              inputs=chosen, unresolved=missing)
(OUT / 'symbol-audit.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
print('%d objects; %d external symbols outside compiled set' % (len(chosen), len(missing)))
print('\n'.join(missing))
