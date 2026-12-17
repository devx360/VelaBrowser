"""Run upstream JSC VM generators, in addition to the LLInt generators."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys
import difflib
import argparse

ROOT = Path(__file__).resolve().parents[2]
JSC = ROOT / 'third_party/wpewebkit/Source/JavaScriptCore'
OUT = ROOT / 'out/jsc-smoke-device/derived'


def run(args, output=None):
    args = [str(arg) for arg in args]
    if output:
        with output.open('wb') as stream:
            subprocess.run(args, cwd=OUT, stdout=stream, check=True)
    else:
        subprocess.run(args, cwd=OUT, check=True)


def unicode_tables():
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / 'yarr').mkdir(exist_ok=True)
    run([sys.executable, JSC / 'parser/generateLexerUnicodePropertyTables.py',
         JSC / 'ucd/UnicodeData.txt', OUT / 'LexerUnicodePropertyTables.h'])
    run([sys.executable, JSC / 'yarr/generateYarrUnicodePropertyTables.py',
         JSC / 'ucd', OUT / 'yarr/UnicodePatternTables.h'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--unicode-tables-only', action='store_true', help='Generate only lexer/regex Unicode property tables')
    args = parser.parse_args()
    if args.unicode_tables_only:
        unicode_tables()
        return
    perl = os.environ.get('PERL') or shutil.which('perl')
    if not perl:
        candidate = Path(r'C:/Ruby40-x64/msys64/usr/bin/perl.exe')
        if candidate.is_file():
            perl = str(candidate)
    if not perl:
        raise SystemExit('Upstream create_hash_table requires Perl. Set PERL to its executable.')
    # The inspector generator invokes Perl by name internally.
    os.environ['PATH'] = str(Path(perl).parent) + os.pathsep + os.environ.get('PATH', '')
    # MSYS Perl's upstream preprocessor path uses MSVC-style switches.
    os.environ['CC'] = str(Path(os.environ.get('XC_TOOLCHAIN', ROOT / 'toolchain/build-msvc-clean/bin')) / 'clang-cl.exe')
    cmake = (JSC / 'CMakeLists.txt').read_text(encoding='utf-8')
    def source_list(name):
        match = re.search(r'set\(' + name + r'\s+(.*?)\n\)', cmake, re.S)
        if not match:
            raise RuntimeError(f'Upstream list not found: {name}')
        return [JSC / item.replace('${JAVASCRIPTCORE_DIR}/', '') for item in match.group(1).split()]
    tables = source_list('JavaScriptCore_OBJECT_LUT_SOURCES')
    for source in tables:
        run([perl, JSC / 'create_hash_table', source], OUT / (source.stem + '.lut.h'))
    run([perl, JSC / 'create_hash_table', JSC / 'parser/Keywords.table'], OUT / 'Lexer.lut.h')
    run([sys.executable, JSC / 'KeywordLookupGenerator.py', JSC / 'parser/Keywords.table'], OUT / 'KeywordLookup.h')
    yarr = OUT / 'yarr'
    yarr.mkdir(exist_ok=True)
    run([sys.executable, JSC / 'yarr/create_regex_tables', yarr / 'RegExpJitTables.h'])
    run([sys.executable, JSC / 'yarr/generateYarrCanonicalizeUnicode', JSC / 'ucd/CaseFolding.txt', yarr / 'YarrCanonicalizeUnicode.cpp'])
    inspector = OUT / 'inspector'
    inspector.mkdir(exist_ok=True)
    run([sys.executable, JSC / 'Scripts/generate-combined-inspector-json.py',
         *source_list('JavaScriptCore_INSPECTOR_DOMAINS'), ''], OUT / 'CombinedDomains.json')
    # MSYS/Cygwin preprocess.pl can swallow a failed cl invocation and emit
    # an empty JS file. Use the same preprocessing operation with native Clang
    # in a staged copy of the generator; preserve the imported WPE source.
    staged_scripts = ROOT / 'out/jsc-vm/inspector-generator'
    shutil.copytree(JSC / 'inspector/scripts', staged_scripts, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns('__pycache__', '*.pyc'))
    generator = staged_scripts / 'generate-inspector-protocol-bindings.py'
    original = generator.read_text(encoding='utf-8')
    before = 'subprocess.check_call(["perl", os.path.join(os.path.dirname(__file__), "codegen", "preprocess.pl"), "--input", temporary_input_filepath, "--defines", protocol.condition_flags, "--output", temporary_output_filepath])'
    clang = str(Path(os.environ.get('XC_TOOLCHAIN', ROOT / 'toolchain/build-msvc-clean/bin')) / 'clang.exe')
    after = 'subprocess.check_call([' + repr(clang) + ', "-E", "-P", "-x", "c++", "-C", "-ffreestanding", *["-D" + flag for flag in protocol.condition_flags.split()], temporary_input_filepath, "-o", temporary_output_filepath])'
    if original.count(before) != 1:
        raise RuntimeError('Inspector preprocessor integration context changed')
    edited = original.replace(before, after)
    generator.write_text(edited, encoding='utf-8')
    (ROOT / 'patches/webkit/xbox-host-inspector-preprocess.patch').write_text(''.join(difflib.unified_diff(
        original.splitlines(True), edited.splitlines(True), fromfile='a/generate-inspector-protocol-bindings.py',
        tofile='b/generate-inspector-protocol-bindings.py')), encoding='utf-8')
    run([sys.executable, generator,
         '--outputDir', inspector, '--framework', 'JavaScriptCore', OUT / 'CombinedDomains.json'])
    if (inspector / 'InspectorBackendCommands.js').stat().st_size < 1000:
        raise RuntimeError('Inspector backend commands generation produced an empty/truncated file')
    unicode_tables()
    print(f'Generated {len(tables)} runtime lookup tables, lexer, Yarr and inspector protocol sources.')


if __name__ == '__main__':
    main()
