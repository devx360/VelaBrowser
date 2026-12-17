"""Stage unmodified upstream JSC headers in the cross build's derived include dir.

All writes are in out/jsc-smoke-device; never touch the imported WebKit tree.
The upstream CMake build normally exports these headers into JavaScriptCore/.
"""
from __future__ import annotations

import hashlib
import json
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
JSC = ROOT / 'third_party/wpewebkit/Source/JavaScriptCore'
DERIVED = ROOT / 'out/jsc-smoke-device/derived'
DEST = DERIVED / 'include/JavaScriptCore'
GENERATED = {
    'Bytecodes.h', 'BytecodeStructs.h', 'BytecodeIndices.h',
    'LLIntDesiredOffsets.h', 'LLIntDesiredSettings.h',
    'AirOpcode.h', 'AirOpcodeGenerated.h', 'AirOpcodeUtils.h',
    'WasmOps.h', 'JSCWebPreferenceOptions.h',
    'LLIntAssembly.h', 'JSCBuiltins.h',
}


def main() -> None:
    if not JSC.is_dir():
        raise SystemExit(f'Missing upstream JSC tree: {JSC}')
    DEST.mkdir(parents=True, exist_ok=True)
    records = []
    duplicate = set()
    for source in sorted(JSC.rglob('*.h')):
        if source.name in GENERATED:
            continue
        if source.name in duplicate:
            # CMake's public JSC header list picks the socket implementation
            # for JSCOnly. Don't randomly overwrite a basename collision.
            if source.name == 'RemoteInspectorServer.h':
                continue  # Not required for ENABLE_REMOTE_INSPECTOR=OFF.
            raise SystemExit(f'Conflicting JSC basename {source.name}: {source}')
        duplicate.add(source.name)
        target = DEST / source.name
        contents = source.read_bytes()
        if not target.is_file() or target.read_bytes() != contents:
            target.write_bytes(contents)
        records.append({
            'source': str(source.relative_to(JSC)).replace('\\', '/'),
            'name': source.name,
            'sha256': hashlib.sha256(contents).hexdigest(),
        })
    export_count = 0
    for name in sorted(GENERATED - {'LLIntAssembly.h'}):
        generated = DERIVED / name
        if name == 'LLIntDesiredOffsets.h' and not generated.is_file():
            (DEST / name).unlink(missing_ok=True)
            continue  # Offsets only exist AFTER the target settings extractor.
        if not generated.is_file():
            raise SystemExit(f'Missing generated JSC header: {generated}. Run prepare-jsc-llint-codegen.py first.')
        # Preserve one physical identity for #pragma once generated headers.
        # Copying Bytecodes.h here and including the derived original elsewhere
        # defines bytecodeCheckpointCountTable twice in the LLInt translation unit.
        (DEST / name).write_text('#include "../../' + name + '"\n', encoding='utf-8')
        export_count += 1
    (DERIVED / 'jsc-header-exports.json').write_text(json.dumps({
        'kind': 'source-hash-manifest',
        'scope': 'unmodified upstream JSC header bytes; no XEX or runtime test claimed',
        'headers': records,
    }, indent=2) + '\n', encoding='utf-8')
    print(f'JSC headers staged: {len(records)} unmodified source headers + {export_count} generated; dir={DEST}', flush=True)


if __name__ == '__main__':
    main()
