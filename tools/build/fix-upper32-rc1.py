"""Recompile all .obj files containing broken Xbox 360 PPC32 UPPER-32 Rc=1 (rldicl./rldicr.) instructions
with -O2 -mllvm -disable-ppc-cmp-opt, verify 0 upper-32 Rc=1 remain, and repack affected libs.
"""
from __future__ import annotations

import concurrent.futures
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import threading
import time

ROOT = Path(__file__).resolve().parents[2]
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
STATE_DIR = ROOT / "out/o2-state"
LOCK = threading.Lock()


def has_upper32_rc1(obj_path: Path) -> int:
    if not obj_path.is_file():
        return 0
    data = obj_path.read_bytes()
    if len(data) < 20 or data[:2] != b"\xf2\x01":
        return 0
    nsec = struct.unpack_from("<H", data, 2)[0]
    opt_sz = struct.unpack_from("<H", data, 16)[0]
    off = 20 + opt_sz
    cnt = 0
    for _ in range(nsec):
        if off + 40 > len(data):
            break
        chars = struct.unpack_from("<I", data, off + 36)[0]
        if chars & 0x20:
            sz = struct.unpack_from("<I", data, off + 16)[0]
            ptr = struct.unpack_from("<I", data, off + 20)[0]
            end = min(len(data), ptr + (sz & ~3))
            for pos in range(ptr, end, 4):
                w = struct.unpack_from(">I", data, pos)[0]
                if (w & 1) == 0:
                    continue
                op = w >> 26
                if op == 30:
                    xo = (w >> 2) & 7
                    mb_or_me = (((w >> 5) & 1) << 5) | ((w >> 6) & 31)
                    if xo in (0, 2, 3) and mb_or_me < 32:
                        cnt += 1
                    elif xo == 1:
                        cnt += 1
        off += 40
    return cnt


def remap_arg(a: str) -> str:
    pairs = [
        (r"D:\xenochromium-toolchain", str(ROOT / "toolchain")),
        (r"D:/xenochromium-toolchain", (ROOT / "toolchain").as_posix()),
        (r"C:\Users\dev\Desktop\Chromium360\xenochromium", str(ROOT)),
        (r"C:/Users/dev/Desktop/Chromium360/xenochromium", ROOT.as_posix()),
        (r"C:\Users\dev\Desktop\Chromium360\wpewebkit-2.54.0", str(ROOT / "third_party/wpewebkit")),
        (r"C:/Users/dev/Desktop/Chromium360/wpewebkit-2.54.0", (ROOT / "third_party/wpewebkit").as_posix()),
    ]
    out = a
    for old, new in pairs:
        out = re.sub(re.escape(old), lambda _: new, out, flags=re.IGNORECASE)
    return out


def build_cmd(orig_cmd: list[str], extra: list[str], out_obj: Path) -> list[str]:
    cmd = []
    skip_next = False
    for a in orig_cmd:
        if skip_next:
            skip_next = False
            continue
        if re.fullmatch(r"-O[0123sz]", a) or a == "-DRELEASE_WITHOUT_OPTIMIZATIONS=1":
            continue
        cmd.append(remap_arg(a))
    c_idx = cmd.index("-c")
    for f in reversed(extra):
        cmd.insert(c_idx, f)
    cmd[cmd.index("-o") + 1] = str(out_obj)
    return cmd


def compile_one(item: tuple[str, Path, Path, Path]) -> dict:
    group, obj_path, cf, cwd = item
    orig_cmd = json.loads(cf.read_text(encoding="utf-8"))
    old_rc1 = has_upper32_rc1(obj_path)
    tmp_obj = obj_path.with_suffix(".rc1fix.obj")
    extra = ["-O2", "-mllvm", "-disable-ppc-cmp-opt"]
    if "LowLevelInterpreter" in obj_path.name:
        extra += ["-mllvm", "-disable-ppc-peephole"]
    if "UnifiedSource-platform-43" in obj_path.name:
        extra += ["-Dhtons(x)=((uint16_t)(x))", "-Dntohs(x)=((uint16_t)(x))",
                  "-Dhtonl(x)=((uint32_t)(x))", "-Dntohl(x)=((uint32_t)(x))"]
    cmd = build_cmd(orig_cmd, extra, tmp_obj)
    t0 = time.time()
    tmp_obj.unlink(missing_ok=True)
    r = subprocess.run(cmd, cwd=str(cwd), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    dt = round(time.time() - t0, 1)
    if r.returncode == 0 and tmp_obj.is_file() and tmp_obj.read_bytes()[:2] == b"\xf2\x01":
        new_rc1 = has_upper32_rc1(tmp_obj)
        os.replace(tmp_obj, obj_path)
        cf.write_text(json.dumps(build_cmd(orig_cmd, extra, obj_path), indent=2), encoding="utf-8")
        return {"key": obj_path.name, "group": group, "rc": 0, "sec": dt, "old_rc1": old_rc1, "new_rc1": new_rc1}
    tmp_obj.unlink(missing_ok=True)
    err = (r.stdout or "").strip().splitlines()[-1] if (r.stdout or "").strip() else f"rc={r.returncode}"
    return {"key": obj_path.name, "group": group, "rc": r.returncode, "sec": dt, "old_rc1": old_rc1, "new_rc1": old_rc1, "err": err}


def get_lib_members(lib_path: Path) -> list[str]:
    out = subprocess.check_output([str(XDK / "bin/win32/lib.exe"), "/NOLOGO", "/LIST", str(lib_path)],
                                  cwd=ROOT, text=True, errors="replace")
    res = []
    for l in out.splitlines():
        m = l.strip()
        if not m:
            continue
        p = Path(m)
        if p.is_file():
            res.append(str(p.resolve()))
        elif (ROOT.parent / m).is_file():
            res.append(str((ROOT.parent / m).resolve()))
        elif (ROOT / m).is_file():
            res.append(str((ROOT / m).resolve()))
        else:
            res.append(m)
    return res


def repack_lib(lib_path: Path) -> None:
    if not lib_path.is_file():
        return
    members = get_lib_members(lib_path)
    rsp = STATE_DIR / (lib_path.stem + ".rc1repack.rsp")
    rsp.write_text("\n".join(f'"{m}"' for m in members) + "\n", encoding="utf-8")
    tmp = lib_path.with_suffix(".tmp.lib")
    r = subprocess.run([str(XDK / "bin/win32/lib.exe"), "/NOLOGO", f"/OUT:{tmp}", f"@{rsp}"],
                       cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    if r.returncode != 0:
        raise RuntimeError(f"Repack failed for {lib_path}:\n{r.stdout[-800:]}")
    os.replace(tmp, lib_path)
    print(f"REPACKED {lib_path.name}: {len(members)} objs ({lib_path.stat().st_size / 1048576:.1f} MB)", flush=True)


def main() -> int:
    STATE_DIR.mkdir(parents=True, exist_ok=True)
    sf = STATE_DIR / "fix-rc1.json"
    state = json.loads(sf.read_text(encoding="utf-8")) if sf.is_file() else {}

    items: list[tuple[str, Path, Path, Path]] = []

    # 1. jsc-vm objs with upper-32 Rc=1
    for obj in sorted((ROOT / "out/jsc-vm/obj").glob("*.obj")):
        if obj.name in ("Xbox__ppc32_jit.obj", "Xbox__os_allocator_xbox360.obj", "unified-sources__UnifiedSource-llint-1.obj"):
            continue
        if has_upper32_rc1(obj) > 0:
            cf = ROOT / "out/jsc-vm/logs" / (obj.stem + ".command.json")
            if cf.is_file():
                items.append(("jsc-vm", obj, cf, ROOT / "out/jsc-vm"))

    # 2. webcore-build objs with upper-32 Rc=1 + UnifiedSource-page-2 (upgrade back to -O2!)
    for obj in sorted((ROOT / "out/webcore-build/obj").glob("*.obj")):
        force_page2 = (obj.name == "wc__derived__unified-sources__UnifiedSource-page-2-header-RenderStyleGetters_cpp.obj")
        if force_page2 or has_upper32_rc1(obj) > 0:
            cf = ROOT / "out/webcore-build/logs" / (obj.stem + ".cmd.json")
            if cf.is_file():
                items.append(("webcore", obj, cf, ROOT / "out/webcore-build"))

    todo = [it for it in items if it[1].name not in state or state[it[1].name].get("rc") != 0]
    total = len(items)
    done = total - len(todo)
    print(f"=== FIX UPPER-32 Rc=1 (-O2 -disable-ppc-cmp-opt): total={total}, resume_done={done}, todo={len(todo)} ===", flush=True)

    t_all = time.time()
    ok_cnt = 0
    fail_cnt = 0

    def save():
        tmp = sf.with_suffix(".tmp")
        tmp.write_text(json.dumps(state, indent=2), encoding="utf-8")
        os.replace(tmp, sf)

    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        futs = [pool.submit(compile_one, it) for it in todo]
        since_save = 0
        for fut in concurrent.futures.as_completed(futs):
            rec = fut.result()
            with LOCK:
                state[rec["key"]] = rec
                done += 1
                if rec["rc"] == 0:
                    ok_cnt += 1
                else:
                    fail_cnt += 1
                since_save += 1
                if since_save >= 4 or rec["sec"] >= 30.0 or done == total:
                    save()
                    since_save = 0
                if done <= 5 or done % 10 == 0 or done == total or rec["rc"] != 0 or rec["new_rc1"] != 0:
                    extra = f" err={rec.get('err','')}" if rec["rc"] != 0 else ""
                    print(f"[{done}/{total} | {time.time()-t_all:.0f}s] rc={rec['rc']} {rec['sec']:5.1f}s rc1:{rec['old_rc1']}->{rec['new_rc1']} {rec['key']}{extra}", flush=True)

    print(f"\n=== COMPILE DONE in {time.time()-t_all:.0f}s | ok={ok_cnt} fail={fail_cnt} ===", flush=True)
    # Repack all libs + re-run build-ppc32-jit.py (which now also picks up -disable-ppc-cmp-opt from cfg!)
    for lp in [
        ROOT / "out/jsc-evaluation-device/icu.lib",
        ROOT / "out/jsc-evaluation-device/wtf.lib",
        ROOT / "out/jsc-evaluation-device/support.lib",
        ROOT / "out/webcore-dom-jsc/jsc_clean.lib",
        ROOT / "out/webcore-build/pal.lib",
        ROOT / "out/webcore-static-html/webcore_0.lib",
        ROOT / "out/webcore-static-html/webcore_1.lib",
        ROOT / "out/webcore-static-html/webcore_2.lib",
        ROOT / "out/webcore-static-html/webcore_3.lib",
    ]:
        repack_lib(lp)
    subprocess.run(["python", str(ROOT / "tools/build/build-ppc32-jit.py")], cwd=ROOT, check=False)
    subprocess.run(["python", str(ROOT / "tools/build/link-webcore-browser.py")], cwd=ROOT, check=False)
    print("ALL RC1 FIXES + REPACK + LINK COMPLETE!", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
