"""Run ECDSA vectors on actual, unsliced BoringSSL with real Windows services."""
from pathlib import Path
import hashlib
import json
import os
import subprocess
import concurrent.futures
from cryptography.hazmat.primitives.asymmetric import ec, utils
from cryptography.hazmat.primitives import hashes, serialization

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'out/boringssl-full/host-ec'
SOURCE = ROOT / 'third_party/boringssl'
OUT.mkdir(parents=True, exist_ok=True)
fixture = ROOT / 'tests/fixtures/ec-vectors.json'
if not fixture.exists():
    vectors = []
    for curve, nid in ((ec.SECP256R1(), 'NID_X9_62_prime256v1'),
                       (ec.SECP384R1(), 'NID_secp384r1'), (ec.SECP521R1(), 'NID_secp521r1')):
        private = ec.generate_private_key(curve)
        public = private.public_key()
        for algorithm in (hashes.SHA256(), hashes.SHA384(), hashes.SHA512()):
            digest = hashlib.new(algorithm.name, b'Xbox complete-source ECDSA regression').digest()
            signature = private.sign(digest, ec.ECDSA(utils.Prehashed(algorithm)))
            public.verify(signature, digest, ec.ECDSA(utils.Prehashed(algorithm)))
            vectors.append(dict(nid=nid, digest=digest.hex(), sig=signature.hex(),
                pub=public.public_bytes(serialization.Encoding.X962,
                    serialization.PublicFormat.UncompressedPoint).hex()))
    fixture.write_text(json.dumps(vectors, indent=2) + '\n', encoding='utf-8')
vectors = json.loads(fixture.read_text(encoding='utf-8'))
drbg_text = (SOURCE / 'crypto/fipsmodule/rand/ctrdrbg_vectors.txt').read_text(encoding='utf-8')
drbg_rows, row = [], {}
for line in drbg_text.splitlines() + ['']:
    if line.startswith('#'):
        continue
    if not line.strip():
        if row:
            drbg_rows.append(row)
            row = {}
    else:
        key, value = line.split('=', 1)
        row[key.strip()] = value.strip()
fields = ['EntropyInput', 'PersonalizationString', 'EntropyInputReseed',
          'AdditionalInputReseed', 'AdditionalInput1', 'AdditionalInput2', 'ReturnedBits']
(OUT / 'full_drbg_vectors.h').write_text(
    'static const char *drbg_vectors[][7] = {\n' + ''.join(
        '{' + ','.join('"' + row[key] + '"' for key in fields) + '},\n'
        for row in drbg_rows) + '};\n', encoding='utf-8')
(OUT / 'full_ec_vectors.h').write_text(
    'static const struct { int nid; const char *pub, *digest, *sig; } vectors[] = {\n' +
    ''.join('{%s,"%s","%s","%s"},\n' % (v['nid'], v['pub'], v['digest'], v['sig'])
            for v in vectors) + '};\n', encoding='utf-8')
vc = Path(os.environ.get('XC_HOST_VC',r'C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional\VC\Tools\MSVC\14.29.30133'))
sdk = Path(os.environ.get('XC_HOST_SDK',ROOT / 'toolchain/host-sdk'))
headers = sdk / 'microsoft.windows.sdk.cpp.10.0.22621.3233/c/Include/10.0.22621.0'
libraries = sdk / 'microsoft.windows.sdk.cpp.x64.10.0.22621.3233/c'
env = os.environ.copy()
env['PATH'] = str(vc / 'bin/Hostx64/x64') + ';' + env['PATH']
env['INCLUDE'] = ';'.join(str(p) for p in (vc / 'include', headers / 'ucrt', headers / 'shared', headers / 'um'))
env['LIB'] = ';'.join(str(p) for p in (vc / 'lib/x64', libraries / 'ucrt/x64', libraries / 'um/x64'))
sources = ['crypto/fipsmodule/bcm.c', 'crypto/mem.c', 'crypto/crypto.c',
           'crypto/err/err.c', 'crypto/thread_win.c', 'crypto/refcount_lock.c',
           'crypto/ex_data.c', 'crypto/stack/stack.c', 'crypto/engine/engine.c',
           'crypto/ecdsa_extra/ecdsa_asn1.c', 'crypto/bytestring/cbs.c',
           'crypto/bytestring/cbb.c', 'crypto/bytestring/ber.c', 'crypto/buf/buf.c',
           'crypto/rand_extra/windows.c', 'crypto/rand_extra/rand_extra.c',
           'crypto/rand_extra/forkunsafe.c', 'crypto/bio/printf.c',
           'crypto/bn_extra/bn_asn1.c', 'crypto/bn_extra/convert.c',
           'crypto/bytestring/asn1_compat.c', 'crypto/bio/bio.c', 'crypto/bio/file.c']
files = [SOURCE / p for p in sources] + [
    SOURCE / 'crypto/err_data.c',
    ROOT / 'tests/boringssl_full_ec_test.c']
checks = []
tree_hash = hashlib.sha256()
# bcm.c includes other .c files, so a top-level mtime check would be unsafe.
for p in sorted(SOURCE.rglob('*')):
    if p.is_file() and p.suffix in ('.c', '.h'):
        tree_hash.update(str(p.relative_to(SOURCE)).encode())
        tree_hash.update(p.read_bytes())
tree_hash.update((OUT / 'full_ec_vectors.h').read_bytes())
tree_hash.update((OUT / 'full_drbg_vectors.h').read_bytes())
for profile, defines in (('native', []), ('scalar32', ['/DXC_CRYPTO_HOST_SCALAR32'])):
    profile_out = OUT / profile
    profile_out.mkdir(exist_ok=True)
    common = [str(vc / 'bin/Hostx64/x64/cl.exe'), '/nologo', '/TC', '/std:c11', '/O2', '/Gy', '/DOPENSSL_NO_ASM',
               '/DBORINGSSL_NO_CXX', '/DXC_P256_PORTABLE_TEST', '/DOPENSSL_NO_SSE2_FOR_TESTING', *defines,
               '/I' + str(SOURCE / 'include'), '/I' + str(SOURCE), '/I' + str(OUT)]
    def compile_one(path):
        obj = profile_out / (path.stem + '.obj')
        stamp = profile_out / (path.stem + '.cache')
        command = common + ['/c', str(path), '/Fo' + str(obj)]
        cache = hashlib.sha256(tree_hash.digest() + path.read_bytes() +
                               json.dumps(command).encode()).hexdigest()
        if obj.is_file() and stamp.is_file() and stamp.read_text() == cache:
            return dict(source=str(path), exit=0, cached=True, command=command)
        result = subprocess.run(command, env=env, cwd=profile_out,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (profile_out / (path.stem + '.log')).write_bytes(result.stdout)
        if result.returncode == 0:
            stamp.write_text(cache)
        return dict(source=str(path), exit=result.returncode, cached=False, command=command)
    with concurrent.futures.ThreadPoolExecutor(max_workers=min(20, os.cpu_count() or 1)) as pool:
        compiled = list(pool.map(compile_one, files))
    entry = dict(profile=profile, compileExit=int(any(c['exit'] for c in compiled)), checks=compiled)
    if entry['compileExit']:
        checks.append(entry)
        print(profile + ': compiler failure; see per-source logs', flush=True)
        continue
    command = [str(vc / 'bin/Hostx64/x64/link.exe'), '/NOLOGO', '/OPT:REF',
               '/OUT:' + str(profile_out / 'ec-tests.exe'),
               *[str(profile_out / (p.stem + '.obj')) for p in files], 'advapi32.lib']
    result = subprocess.run(command, env=env, cwd=profile_out,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (profile_out / 'link.log').write_bytes(result.stdout)
    entry.update(linkExit=result.returncode, linkCommand=command)
    if result.returncode == 0:
        run = subprocess.run([profile_out / 'ec-tests.exe'], env=env,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (profile_out / 'test.log').write_bytes(run.stdout)
        entry['testExit'] = run.returncode
        print(profile + ': ' + run.stdout.decode(errors='replace'), flush=True)
    else:
        print(profile + ': ' + result.stdout.decode(errors='replace')[-6500:], flush=True)
    checks.append(entry)
(OUT / 'result.json').write_text(json.dumps(dict(status='host-only', checks=checks,
    sourceTreeSha256=tree_hash.hexdigest(),
    fixtureSha256=hashlib.sha256(fixture.read_bytes()).hexdigest()), indent=2) + '\n', encoding='utf-8')
raise SystemExit(any(c.get('testExit', 1) != 0 for c in checks))
