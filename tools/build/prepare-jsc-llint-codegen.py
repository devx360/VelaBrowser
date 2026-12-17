"""Stage upstream LLInt CLoop generators for target-object based cross builds.

This is preparatory tooling, NOT an XEX build gate.  It deliberately refuses
foreign-machine extractor artifacts; offsets must be from the Xbox target.
"""
from __future__ import annotations

import argparse
import difflib
import hashlib
import json
import shutil
import subprocess
import sys
import os
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WPE_SOURCE = ROOT / 'third_party/wpewebkit/Source'
JSC = WPE_SOURCE / 'JavaScriptCore'
WTF = WPE_SOURCE / 'WTF'
DERIVED = ROOT / 'out/jsc-smoke-device/derived'
ASM = JSC / 'llint/LowLevelInterpreter.asm'
RUBY = os.environ.get('RUBY') or shutil.which('ruby') or 'C:/Ruby40-x64/bin/ruby.exe'


def xbox_coff_object(path: Path) -> bool:
    """Disallow cross-platform PPC ELF objects: its layout is not Xbox XDK ABI."""
    if not path.is_file() or path.stat().st_size < 20:
        return False
    with path.open('rb') as f:
        header = f.read(20)
    return header[:2] == b'\xf2\x01' and header[:4] != b'\x7fELF'


def run(args: list[str]) -> None:
    print('+', *args, flush=True)
    subprocess.run(args, check=True, cwd=DERIVED)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--settings-object', type=Path, help='PPCBE object produced by the real target LLIntSettingsExtractor')
    parser.add_argument('--offsets-object', type=Path, help='PPCBE object produced by the real target LLIntOffsetsExtractor')
    args = parser.parse_args()
    if args.offsets_object and not args.settings_object:
        parser.error('--offsets-object requires --settings-object')
    if shutil.which(RUBY) is None:
        parser.error('Ruby is required by upstream WebKit CLoop generators but was not found in PATH. Run `ruby --version` in this console, then rerun the build.')
    for p in (ASM, JSC / 'offlineasm/generate_settings_extractor.rb', JSC / 'offlineasm/generate_offset_extractor.rb', JSC / 'offlineasm/asm.rb'):
        if not p.is_file():
            parser.error(f'Missing upstream WPE 2.54.0 input: {p}')
    DERIVED.mkdir(parents=True, exist_ok=True)
    # Never accidentally accept an LLIntAssembly.h from a previous machine or
    # incomplete run. The only publishable output is from BOTH target objects.
    if not args.offsets_object:
        (DERIVED / 'LLIntAssembly.h').unlink(missing_ok=True)
    if not args.settings_object:
        (DERIVED / 'LLIntDesiredOffsets.h').unlink(missing_ok=True)
        (DERIVED / 'include/JavaScriptCore/LLIntDesiredOffsets.h').unlink(missing_ok=True)
    # Derived headers are part of the upstream compile contract even with
    # WebAssembly disabled. A real LLIntOffsetsExtractor includes BytecodeStructs
    # -> BytecodeDumper -> WasmOps, and OptionsList -> JSCWebPreferenceOptions.
    # Generating them removes false missing-header failures during target compile.
    wasm_ops = DERIVED / 'WasmOps.h'
    run([sys.executable, str(JSC / 'wasm/generateWasmOpsHeader.py'),
         str(JSC / 'wasm/wasm.json'), str(wasm_ops)])
    run([RUBY, str(WTF / 'Scripts/GeneratePreferences.rb'),
         '--frontend', 'JavaScriptCore', '--outputDir', str(DERIVED),
         '--template', str(JSC / 'Scripts/PreferencesTemplates/JSCWebPreferenceOptions.h.erb'),
         str(WTF / 'Scripts/Preferences/UnifiedWebPreferences.yaml')])
    # Upstream CMake also generates JSCBuiltins.h/.cpp before compiling the
    # full LLInt CLoop; use CMake's authoritative builtin .js list, not a
    # guessed subset or hard-coded generated contents.
    import re
    cmake_text = (JSC / 'CMakeLists.txt').read_text(encoding='utf-8')
    match = re.search(r'set\(JavaScriptCore_BUILTINS_SOURCES\s+(.*?)\n\)', cmake_text, flags=re.S)
    if not match:
        raise SystemExit('Cannot locate upstream JavaScriptCore_BUILTINS_SOURCES')
    builtin_files = []
    for item in re.findall(r'\$\{JAVASCRIPTCORE_DIR\}/([^\s)]+\.js)', match.group(1)):
        filename = JSC / item
        if not filename.is_file():
            raise SystemExit(f'Missing upstream builtin JS source: {filename}')
        builtin_files.append(str(filename))
    if len(builtin_files) < 20:
        raise SystemExit('Unexpectedly small upstream builtins source list')
    run([sys.executable, str(JSC / 'Scripts/generate-js-builtins.py'),
         '--framework', 'JavaScriptCore', '--output-directory', str(DERIVED),
         '--combined', *builtin_files])
    run([RUBY, str(JSC / 'b3/air/opcode_generator.rb'),
         str(JSC / 'b3/air/AirOpcode.opcodes')])
    # WebKit's build exports all derived headers under JavaScriptCore/; make
    # forwarding headers so #pragma once sees one physical file, without symlinks.
    export_root = DERIVED / 'include/JavaScriptCore'
    export_root.mkdir(parents=True, exist_ok=True)
    for name in ('WasmOps.h', 'JSCWebPreferenceOptions.h',
                 'AirOpcode.h', 'AirOpcodeGenerated.h', 'AirOpcodeUtils.h', 'JSCBuiltins.h'):
        source = DERIVED / name
        if not source.is_file():
            parser.error(f'Upstream generator failed to produce {source}')
        (export_root / name).write_text('#include "../../' + name + '"\n', encoding='utf-8')
    # The previous real Xbox opcode gate pins the upstream-generated opcode
    # IDs. Verify the exact upstream inputs before attempting portability fixes.
    # Do NOT accept a different opcode set or silently bypass the validation.
    def sha256(path):
        return hashlib.sha256(path.read_bytes()).hexdigest() if path.is_file() else 'missing'

    pinned_sources = (
        (JSC / 'bytecode/BytecodeList.rb',
         '959293dcf155bbb3dd89553590eff0f70b9e0b2181f64515f9e1b80a10ccd637'),
        (JSC / 'generator/Section.rb',
         'c0718da3ac0f275348cb6415a34b5314f1b5daef05ab20a5b06aa36a2fbaa274'),
    )
    for source, expected_sha in pinned_sources:
        if sha256(source) != expected_sha:
            parser.error(f'Upstream bytecode generator input changed: {source} (SHA256 {sha256(source)}). Xbox opcode ABI is pinned; refusing unsafe regeneration.')
    bytecodes = DERIVED / 'Bytecodes.h'
    generated_source = ROOT / 'third_party/jsc-generated/Bytecodes.h'
    expected_sha = '5afdfd7a0e58336aceee5671e1f2ae16654d74057e048ac771bd563ca62a1aa0'
    if sha256(generated_source) != expected_sha:
        parser.error(f'Device-tested Bytecodes.h is missing or altered: {generated_source}. Expected SHA256 {expected_sha}; got {sha256(generated_source)}.')
    generator_args = [str(JSC / 'generator/main.rb'),
                      '--bytecodes_h', str(bytecodes),
                      '--init_bytecodes_asm', str(DERIVED / 'InitBytecodes.asm'),
                      '--bytecode_structs_h', str(DERIVED / 'BytecodeStructs.h'),
                      '--bytecode_indices_h', str(DERIVED / 'BytecodeIndices.h'),
                      str(JSC / 'bytecode/BytecodeList.rb'),
                      '--wasm_json', str(JSC / 'wasm/wasm.json'),
                      '--bytecode_dumper', str(DERIVED / 'BytecodeDumperGenerated.cpp')]

    def normalized(contents: bytes) -> bytes:
        # Windows Ruby's text-mode writes can use CRLF; the pinned file uses LF.
        return contents.replace(b'\r\n', b'\n').replace(b'\r', b'\n')

    canonical = normalized(generated_source.read_bytes())
    run([RUBY, *generator_args])
    if normalized(bytecodes.read_bytes()) != canonical:
        # CRuby Array#sort has no stability guarantee for equal priorities.
        # Regenerate *all* dependent outputs with original order as tie-break.
        # Upstream generator sources are unchanged, and the result must still
        # match the byte-for-byte device-tested header after newline handling.
        stable_sort = ROOT / 'tools/build/stabilize-jsc-bytecode-sort.rb'
        if not stable_sort.is_file():
            parser.error(f'Missing Ruby opcode portability shim: {stable_sort}')
        print('Ruby opcode order differs; retrying upstream generator with stable source-order ties.', flush=True)
        run([RUBY, '-r', str(stable_sort), *generator_args])
    actual = normalized(bytecodes.read_bytes())
    if actual != canonical:
        diagnostic = DERIVED.parent / 'logs/bytecodes-mismatch.diff'
        diagnostic.parent.mkdir(parents=True, exist_ok=True)
        delta = ''.join(difflib.unified_diff(
            canonical.decode('utf-8', 'replace').splitlines(keepends=True),
            actual.decode('utf-8', 'replace').splitlines(keepends=True),
            fromfile='device-tested/Bytecodes.h', tofile='generated/Bytecodes.h', n=3))
        diagnostic.write_text(delta[:200000], encoding='utf-8')
        parser.error(f'Bytecodes.h still differs after stable sorting. Expected SHA256 {expected_sha}; generated normalized SHA256 {hashlib.sha256(actual).hexdigest()}. First differences saved to {diagnostic}. Refusing opcode ABI mismatch.')
    # Publish the exact tested header, not a variant with Windows CRLF.
    # All other dependent outputs are from the same successful generator run.
    shutil.copyfile(generated_source, bytecodes)
    print('Bytecodes.h: Xbox opcode ABI matches device-tested header (194 bytecodes).', flush=True)
    for name in ('Bytecodes.h', 'BytecodeStructs.h', 'BytecodeIndices.h'):
        (export_root / name).write_text('#include "../../' + name + '"\n', encoding='utf-8')
    incs = ['-I' + str(DERIVED) + '/', '-I' + str(JSC / 'llint') + '/']
    settings = DERIVED / 'LLIntDesiredSettings.h'
    run([RUBY, str(JSC / 'offlineasm/generate_settings_extractor.rb'), *incs, str(ASM), str(settings), 'C_LOOP'])
    (export_root / 'LLIntDesiredSettings.h').write_text('#include "../../LLIntDesiredSettings.h"\n', encoding='utf-8')
    if not args.settings_object:
        print('STOP: generated upstream bytecode, WasmOps, preferences, AirOpcode and settings.')
        print('Compile the unmodified upstream LLIntSettingsExtractor.cpp for Xbox PPCBE first.')
        return
    settings_obj = args.settings_object.resolve()
    if not xbox_coff_object(settings_obj):
        parser.error('Settings extractor must be Xbox PPCBE COFF (0x01F2); ELF PPC has the wrong XDK ABI')
    offsets = DERIVED / 'LLIntDesiredOffsets.h'
    run([RUBY, str(JSC / 'offlineasm/generate_offset_extractor.rb'), *incs, str(ASM), str(settings_obj), str(offsets), 'C_LOOP', 'normal'])
    # The target settings must be PPC32 JSValue32_64 (not host JSVALUE64).
    # Prevent a previous host compilation from accidentally selecting offsets.
    conditions = [line.strip() for line in offsets.read_text(encoding='utf-8').splitlines() if line.startswith('#if ')]
    if not any('OFFLINE_ASM_C_LOOP' in line and '!OFFLINE_ASM_JSVALUE64' in line
               and '!OFFLINE_ASM_ADDRESS64' in line and '!OFFLINE_ASM_JIT' in line
               for line in conditions):
        offsets.unlink(missing_ok=True)
        parser.error('Target offsets condition must be C_LOOP, JSValue32_64, address32, no JIT')
    (export_root / 'LLIntDesiredOffsets.h').write_text('#include "../../LLIntDesiredOffsets.h"\n', encoding='utf-8')
    if not args.offsets_object:
        print('STOP: offsets source generated. Compile the real upstream LLIntOffsetsExtractor.cpp for Xbox PPCBE.')
        return
    offset_obj = args.offsets_object.resolve()
    if not xbox_coff_object(offset_obj):
        parser.error('Offsets extractor must be Xbox PPCBE COFF (0x01F2); ELF PPC has the wrong XDK ABI')
    assembly = DERIVED / 'LLIntAssembly.h'
    run([RUBY, str(JSC / 'offlineasm/asm.rb'), *incs, str(ASM), str(offset_obj), str(assembly), 'normal'])
    first = assembly.read_text(encoding='utf-8').splitlines()[0]
    required = ('OFFLINE_ASM_C_LOOP', '!OFFLINE_ASM_JSVALUE64',
                '!OFFLINE_ASM_ADDRESS64', '!OFFLINE_ASM_JIT')
    if not all(macro in first for macro in required):
        assembly.unlink(missing_ok=True)
        parser.error(f'Generated LLInt does not match 32-bit C_LOOP/no-JIT contract: {first}')
    print(f'Generated target-layout LLInt: {assembly}')


if __name__ == '__main__':
    main()
