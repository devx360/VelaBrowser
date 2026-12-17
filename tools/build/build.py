"""Native Xbox build entry point: HTTPS shell or explicit WebKit/JSC device gates."""
from pathlib import Path
import argparse,json,os,subprocess,sys
ROOT=Path(__file__).resolve().parents[2]
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--shell-only',action='store_true',help='Build UI/TCP shell without HTTPS.')
p.add_argument('--wpe-runtime-check',action='store_true',help='Stage and check the separate WPE runtime candidate; no XEX.')
p.add_argument('--wpe-runtime-device',action='store_true',help='Build the isolated runtime test XEX after prerequisite checks.')
p.add_argument('--wtf-platform-device',action='store_true',help='Build the WTF/Xbox platform capability XEX after prerequisite checks.')
p.add_argument('--wtf-upstream-device',action='store_true',help='Build the first XEX linking real WebKit WTF StackBounds code.')
p.add_argument('--wtf-thread-device',action='store_true',help='Build the upstream WTF mutex/condition/TLS device gate.')
p.add_argument('--bmalloc-vm-device',action='store_true',help='Build the upstream bmalloc VMAllocate Xbox device gate.')
p.add_argument('--icu-abi-device',action='store_true',help='Build the ICU 74.2 PPC32/big-endian ABI header device gate.')
p.add_argument('--icu-common-device',action='store_true',help='Build a real minimal ICU 74.2 common-core implementation device gate.')
p.add_argument('--icu-jsc-unicode-device',action='store_true',help='Build ICU 74.2 properties/case/NFC-NFD core needed by JSC bootstrap.')
p.add_argument('--jsc-value-device',action='store_true',help='Build the upstream JSC::JSValue PPC32/CLoop scalar-ABI XEX gate.')
p.add_argument('--wtf-page-reservation-device',action='store_true',help='Build upstream WTF::PageReservation JSC CLoop stack-VM XEX gate.')
p.add_argument('--jsc-register-stack-device',action='store_true',help='Build real JSC::Register slots on WTF::PageReservation Xbox device gate.')
p.add_argument('--jsc-opcode-device',action='store_true',help='Build generated upstream JSC bytecode and JSInstruction decoding XEX gate.')
p.add_argument('--jsc-cloop-target-device',action='store_true',help='Compile real Xbox PPCBE LLInt CLoop and build native XEX proof gate (not JS execution).')
p.add_argument('--jsc-evaluation-device',action='store_true',help='Build the real JSC VM evaluation XEX, including ICU and CLoop.')
p.add_argument('--jobs',type=int,default=2,help='Parallel compilation units for the JSC evaluation target.')
a=p.parse_args()
if a.jobs < 1:p.error('--jobs must be positive')
os.chdir(ROOT)
def run(script,*args,allowed=(0,)):
    print('\n== '+script+' ==',flush=True)
    result=subprocess.run([sys.executable,ROOT/'tools/build'/script,*map(str,args)],cwd=ROOT)
    if result.returncode not in allowed:raise SystemExit(result.returncode)
if a.wpe_runtime_check or a.wpe_runtime_device or a.wtf_platform_device or a.wtf_upstream_device or a.wtf_thread_device or a.bmalloc_vm_device or a.icu_abi_device or a.icu_common_device or a.icu_jsc_unicode_device or a.jsc_value_device or a.wtf_page_reservation_device or a.jsc_register_stack_device or a.jsc_opcode_device or a.jsc_cloop_target_device or a.jsc_evaluation_device:
    if a.shell_only:p.error('WPE/WTF device checks cannot be combined with --shell-only')
    run('stage-libcxx20-xbox.py')
    run('stage-webkit-platform.py')
    run('test-runtime-threads.py')
    run('audit-webkit-prerequisites.py','--modern-runtime')
    if a.jsc_evaluation_device:
        run('fetch-icu74.py')
        run('fetch-libcxxabi20.py')
        run('fetch-musl-math.py')
        run('fetch-icu74-data.py')
        run('compile-jsc-llint-target-offsets.py','--extractors-only')
        run('prepare-jsc-vm-codegen.py')
        run('test-bmalloc-heap.py')
        run('verify-jsc-vm-offsets.py')
        run('build-jsc-vm.py','--all-wtf','--jobs',a.jobs)
        run('build-jsc-vm.py','--all-icu','--jobs',a.jobs)
        run('build-jsc-vm.py','--all-jsc','--unified','--jobs',a.jobs)
        run('build-jsc-vm.py','--support','--jobs',a.jobs)
        run('link-jsc-evaluation-device.py')
        raise SystemExit(0)
    if a.wpe_runtime_device:
        run('build-wpe-runtime-device.py')
        raise SystemExit(0)
    if a.wtf_platform_device:
        run('build-wtf-platform-device.py')
        raise SystemExit(0)
    if a.wtf_upstream_device:
        run('build-wtf-upstream-device.py')
        raise SystemExit(0)
    if a.wtf_thread_device:
        run('build-wtf-thread-device.py')
        raise SystemExit(0)
    if a.bmalloc_vm_device:
        run('build-bmalloc-vm-device.py')
        raise SystemExit(0)
    if a.icu_abi_device:
        run('build-icu-abi-device.py')
        raise SystemExit(0)
    if a.icu_common_device:
        run('fetch-icu74.py')
        run('build-icu-common-device.py')
        raise SystemExit(0)
    if a.icu_jsc_unicode_device:
        run('fetch-icu74.py')
        run('build-icu-jsc-unicode-device.py')
        raise SystemExit(0)
    if a.jsc_value_device:
        run('build-jsc-value-device.py')
        raise SystemExit(0)
    if a.wtf_page_reservation_device:
        run('build-wtf-page-reservation-device.py')
        raise SystemExit(0)
    if a.jsc_register_stack_device:
        run('build-jsc-register-stack-device.py')
        raise SystemExit(0)
    if a.jsc_opcode_device:
        run('build-jsc-opcode-device.py')
        raise SystemExit(0)
    if a.jsc_cloop_target_device:
        run('build-jsc-cloop-target-device.py')
        raise SystemExit(0)
    print('WPE prerequisite checks passed. No complete runtime link, XEX or device test performed.')
    raise SystemExit(0)
if not a.shell_only:
    for relative in ('third_party/boringssl-upstream/FETCH.json','third_party/libcxx-upstream/FETCH.json','resources/certs/cacert.pem'):
        if not (ROOT/relative).is_file():raise SystemExit('Missing dependency: '+relative+'; see docs/BUILDING.md')
    run('stage-boringssl-full.py')
    run('stage-libcxx-xbox.py')
    run('prepare-boringssl-errors.py')
    report_path=ROOT/'out/boringssl-full/compile-audit-libcxx.json'
    report_path.unlink(missing_ok=True)
    run('audit-boringssl-full.py','--libcxx',ROOT/'third_party/libcxx-xbox/include',allowed=(0,1))
    if not report_path.is_file():raise SystemExit('Compiler audit did not produce a report; see error above.')
    audit=json.loads(report_path.read_text())
    if audit['translationUnits']!=263:raise SystemExit('Unexpected BoringSSL source list.')
    excluded={'crypto/bio/connect.c','crypto/bio/fd.c','crypto/bio/socket_helper.c'}
    failed=[c['source'] for c in audit['checks'] if c['exit']!=0 and c['source'] not in excluded]
    if failed:raise SystemExit('Compilation failed: '+', '.join(failed))
    run('test-crypto-thread-bridge.py')
run('build-shell.py',*(['--https'] if not a.shell_only else []))
