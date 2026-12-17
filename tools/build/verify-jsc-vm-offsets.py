"""Compare VM-profile target offsets against those used by the real CLoop assembly."""
from pathlib import Path
import hashlib
import json
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'out/jsc-vm'
BASE = ROOT / 'out/jsc-smoke-device'
ASM = ROOT / 'third_party/wpewebkit/Source/JavaScriptCore/offlineasm'

def main():
    manifest = OUT / 'offset-verification.json'
    manifest.unlink(missing_ok=True)
    subprocess.run([sys.executable, str(ROOT / 'tools/build/build-jsc-vm.py'),
        '--source', 'llint/LLIntSettingsExtractor.cpp', '--source', 'llint/LLIntOffsetsExtractor.cpp',
        '--jobs', '1'], cwd=ROOT, check=True)
    ruby = shutil.which('ruby')
    if not ruby:
        candidate = Path('C:/Ruby40-x64/bin/ruby.exe')
        ruby = str(candidate) if candidate.is_file() else None
    if not ruby:
        raise SystemExit('Ruby is required to read target offsets using upstream offlineasm.')
    objects = [BASE / 'obj/LLIntSettingsExtractor.obj', BASE / 'obj/LLIntOffsetsExtractor.obj',
               OUT / 'obj/llint__LLIntSettingsExtractor.obj', OUT / 'obj/llint__LLIntOffsetsExtractor.obj']
    for obj in objects:
        if not obj.is_file() or obj.read_bytes()[:2] != b'\xf2\x01':
            raise SystemExit('Expected Xbox PPCBE COFF: ' + str(obj))
    code = '''
baseline = [configurationIndices(ARGV[0]), offsetsAndConfigurationIndex(ARGV[1])]
actual = [configurationIndices(ARGV[2]), offsetsAndConfigurationIndex(ARGV[3])]
raise "VM profile changes CLoop settings or field offsets; regenerate target assembly" unless baseline == actual
puts JSON.generate({match: true, configurations: actual[0], offsets: actual[1].map { |entry| entry[0].length }})
'''
    command = [ruby, '-I' + str(ASM), '-rjson', '-roffsets', '-e', code, *map(str, objects)]
    result = subprocess.run(command, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    (OUT / 'offset-comparison.log').write_bytes(result.stdout + result.stderr)
    if result.returncode:
        print((result.stdout + result.stderr).decode(errors='backslashreplace'))
        raise SystemExit(result.returncode)
    compared = json.loads(result.stdout)
    compared['assemblySHA256'] = hashlib.sha256((BASE / 'derived/LLIntAssembly.h').read_bytes()).hexdigest()
    compared['objects'] = [{'path': str(obj), 'sha256': hashlib.sha256(obj.read_bytes()).hexdigest()} for obj in objects]
    manifest.write_text(json.dumps(compared, indent=2), encoding='utf-8')
    print('VM/CLoop target settings and field offsets match:', compared['offsets'])

if __name__ == '__main__':
    main()
