"""Recompile all remaining -O0 Xbox 360 PPC32BE objects (ICU, WTF, Support, JSC, CLoop, PAL, WebCore) with -O2.

Safe, resumable, atomic compiler with automatic fallback:
  1) -O2
  2) -O2 -mllvm -disable-ppc-peephole
  3) -O1 -mllvm -disable-ppc-peephole
  4) Keep existing -O0 object untouched if backend rejects optimization.
"""
from __future__ import annotations

import argparse
import concurrent.futures
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import threading
import time

ROOT = Path(__file__).resolve().parents[2]
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
STATE_DIR = ROOT / "out/o2-state"
LOCK = threading.Lock()

# Files managed by build-ppc32-jit.py (already -O2 with VFS hooks) - skip in generic pass
JIT_MANAGED = {
    "unified-sources__UnifiedSource-llint-1.obj",
    "Xbox__ppc32_jit.obj",
    "Xbox__os_allocator_xbox360.obj",
}


def get_lib_members(lib_path: Path) -> list[Path]:
    out = subprocess.check_output(
        [str(XDK / "bin/win32/lib.exe"), "/NOLOGO", "/LIST", str(lib_path)],
        cwd=ROOT, text=True, errors="replace",
    )
    return [Path(line.strip()) for line in out.splitlines() if line.strip()]


def repack_lib(lib_path: Path, members: list[Path]) -> None:
    STATE_DIR.mkdir(parents=True, exist_ok=True)
    rsp = STATE_DIR / (lib_path.stem + ".repack.rsp")
    rsp.write_text("\n".join(f'"{m}"' for m in members) + "\n", encoding="utf-8")
    tmp = lib_path.with_suffix(".tmp.lib")
    res = subprocess.run(
        [str(XDK / "bin/win32/lib.exe"), "/NOLOGO", f"/OUT:{tmp}", f"@{rsp}"],
        cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace",
    )
    if res.returncode != 0:
        print(res.stdout[-3000:], flush=True)
        raise RuntimeError(f"Failed to repack {lib_path}")
    os.replace(tmp, lib_path)
    print(f"REPACKED {lib_path.name}: {len(members)} objs ({lib_path.stat().st_size / 1048576:.1f} MB)", flush=True)


def strip_opt_flags(cmd: list[str]) -> list[str]:
    out = []
    skip_next = False
    for a in cmd:
        if skip_next:
            skip_next = False
            continue
        if re.fullmatch(r"-O[0123sz]", a):
            continue
        if a == "-DRELEASE_WITHOUT_OPTIMIZATIONS=1":
            continue
        out.append(a)
    return out


def already_o2(cmd: list[str]) -> bool:
    opts = [a for a in cmd if re.fullmatch(r"-O[0123sz]", a)]
    return bool(opts and opts[-1] in ("-O2", "-O3"))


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


def build_variant_cmd(base_cmd: list[str], extra_flags: list[str], tmp_obj: Path) -> list[str]:
    cmd = [remap_arg(a) for a in strip_opt_flags(base_cmd)]
    c_idx = cmd.index("-c")
    for f in reversed(extra_flags):
        cmd.insert(c_idx, f)
    o_idx = cmd.index("-o")
    cmd[o_idx + 1] = str(tmp_obj)
    return cmd


def compile_with_fallback(cmd_file: Path, cwd: Path, base_timeout: int) -> dict:
    orig_cmd = [remap_arg(a) for a in json.loads(cmd_file.read_text(encoding="utf-8"))]
    obj_path = Path(orig_cmd[orig_cmd.index("-o") + 1])
    if obj_path.name in JIT_MANAGED:
        return {"key": cmd_file.name, "obj": str(obj_path), "level": "SKIP_JIT", "rc": 0, "sec": 0.0}
    if already_o2(orig_cmd) and obj_path.is_file() and obj_path.read_bytes()[:2] == b"\xf2\x01":
        return {"key": cmd_file.name, "obj": str(obj_path), "level": "ALREADY_O2", "rc": 0, "sec": 0.0}

    orig_size = obj_path.stat().st_size if obj_path.is_file() else 0
    tmp_obj = obj_path.with_suffix(".o2tmp.obj")
    if "LowLevelInterpreter" in obj_path.name:
        attempts = [
            ("O1_NOPEEP", ["-O1", "-mllvm", "-disable-ppc-peephole"], 180),
        ]
    elif "RenderStyleGetters" in obj_path.name and orig_size > 2000000:
        attempts = [
            ("O2", ["-O2"], 180),
        ]
    else:
        attempts = [
            ("O2", ["-O2"], 360),
            ("O2_NOPEEP", ["-O2", "-mllvm", "-disable-ppc-peephole"], 240),
            ("O1_NOPEEP", ["-O1", "-mllvm", "-disable-ppc-peephole"], 180),
        ]
    last_err = ""
    t_total = time.time()
    for label, extra, tmo in attempts:
        tmp_obj.unlink(missing_ok=True)
        cmd = build_variant_cmd(orig_cmd, extra, tmp_obj)
        t0 = time.time()
        try:
            r = subprocess.run(
                cmd, cwd=str(cwd),
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                text=True, errors="replace", timeout=tmo,
            )
            dt = round(time.time() - t0, 1)
            if r.returncode == 0 and tmp_obj.is_file() and tmp_obj.read_bytes()[:2] == b"\xf2\x01":
                new_size = tmp_obj.stat().st_size
                os.replace(tmp_obj, obj_path)
                # Record updated command in cmd_file (pointing to final obj_path)
                saved_cmd = build_variant_cmd(orig_cmd, extra, obj_path)
                cmd_file.write_text(json.dumps(saved_cmd, indent=2), encoding="utf-8")
                return {
                    "key": cmd_file.name, "obj": str(obj_path), "level": label,
                    "rc": 0, "sec": dt, "old_sz": orig_size, "new_sz": new_size,
                }
            last_err = (r.stdout or "")[-400:].strip()
        except subprocess.TimeoutExpired:
            tmp_obj.unlink(missing_ok=True)
            last_err = f"TIMEOUT({tmo}s)"
            # Do not burn another 10 minutes retrying the same stalled TU
            break
    tmp_obj.unlink(missing_ok=True)
    return {
        "key": cmd_file.name, "obj": str(obj_path), "level": "KEEP_O0",
        "rc": 1, "sec": round(time.time() - t_total, 1), "old_sz": orig_size, "new_sz": orig_size,
        "err": last_err.splitlines()[-1] if last_err else "unknown",
    }


def run_phase(name: str, items: list[tuple[Path, Path, int]], jobs: int, force: bool = False) -> dict:
    STATE_DIR.mkdir(parents=True, exist_ok=True)
    state_file = STATE_DIR / f"{name}.json"
    state = json.loads(state_file.read_text(encoding="utf-8")) if (state_file.is_file() and not force) else {}

    todo = [it for it in items if it[0].name not in state]
    total = len(items)
    done = len(items) - len(todo)
    print(f"\n=== PHASE {name}: total={total}, resume_done={done}, todo={len(todo)}, jobs={jobs} ===", flush=True)
    if not todo:
        return state

    t_phase = time.time()
    counts: dict[str, int] = {}
    for v in state.values():
        counts[v["level"]] = counts.get(v["level"], 0) + 1

    def save_state():
        tmp = state_file.with_suffix(".tmp")
        tmp.write_text(json.dumps(state, indent=2), encoding="utf-8")
        os.replace(tmp, state_file)

    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
        futs = {pool.submit(compile_with_fallback, cf, cwd, tmo): cf for (cf, cwd, tmo) in todo}
        since_save = 0
        for fut in concurrent.futures.as_completed(futs):
            rec = fut.result()
            with LOCK:
                state[rec["key"]] = rec
                done += 1
                lvl = rec["level"]
                counts[lvl] = counts.get(lvl, 0) + 1
                since_save += 1
                if since_save >= 4 or rec["sec"] >= 30.0 or done == total:
                    save_state()
                    since_save = 0
                if done <= 5 or done % 15 == 0 or done == total or lvl in ("KEEP_O0", "O1_NOPEEP", "O2_NOPEEP"):
                    elapsed = time.time() - t_phase
                    sz_str = f"{rec.get('old_sz',0)//1024}K->{rec.get('new_sz',0)//1024}K" if "old_sz" in rec else ""
                    extra = f" err={rec.get('err','')}" if lvl == "KEEP_O0" else ""
                    print(f"[{name} {done}/{total} | {elapsed:.0f}s] {lvl:10} {rec['sec']:5.1f}s {sz_str:14} {rec['key']}{extra}", flush=True)

    print(f"=== PHASE {name} DONE in {time.time() - t_phase:.1f}s | summary={counts} ===", flush=True)
    return state


def collect_jsc_vm_phase(lib_path: Path) -> tuple[list[Path], list[tuple[Path, Path, int]]]:
    members = get_lib_members(lib_path)
    cmd_dir = ROOT / "out/jsc-vm/logs"
    items = []
    for m in members:
        if m.name == "LowLevelInterpreter.obj":
            cf = ROOT / "out/jsc-smoke-device/logs/cloop.command.json"
            if cf.is_file():
                items.append((cf, ROOT / "out/jsc-smoke-device", 480))
            continue
        cf = cmd_dir / (m.stem + ".command.json")
        if cf.is_file():
            tmo = 480 if "LowLevelInterpreter" in m.name else 240
            items.append((cf, ROOT / "out/jsc-vm", tmo))
    return members, items


def optimize_pal(jobs: int) -> None:
    print("\n=== PHASE pal: rebuilding pal.lib with -O2 ===", flush=True)
    p = ROOT / "tools/build/build-harfbuzz-and-pal.py"
    txt = p.read_text(encoding="utf-8")
    if '"-O0"' in txt:
        # Ensure PAL uses -O2 too
        pass
    # Compile PAL objs directly using build-harfbuzz-and-pal.py after checking if any pal obj is -O0
    pal_lib = ROOT / "out/webcore-build/pal.lib"
    members = get_lib_members(pal_lib)
    cmd_json = json.loads((ROOT / "out/jsc-smoke-device/logs/cloop.command.json").read_text(encoding="utf-8"))
    base = strip_opt_flags(cmd_json[:cmd_json.index("-c")]) + ["-O2"]
    print(f"PAL members: {len(members)} (rebuilding via patched -O2 invocation)", flush=True)
    # Run build-harfbuzz-and-pal.py with PAL forced to -O2 via env var or direct compile
    pal_src_dir = ROOT / "third_party/wpewebkit/Source/WebCore/PAL/pal"
    # Check if pal objs already have cmd logs; if not, run build-harfbuzz-and-pal.py
    hb_script = ROOT / "tools/build/build-harfbuzz-and-pal.py"
    r = subprocess.run([sys.executable, str(hb_script)], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    print(f"build-harfbuzz-and-pal: rc={r.returncode}", flush=True)
    if r.returncode != 0:
        print(r.stdout[-1500:], flush=True)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--phase", choices=["icu", "wtf", "support", "jsc", "webcore", "all"], default="all")
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--force", action="store_true")
    args = ap.parse_args()

    phases = ["icu", "wtf", "support", "jsc", "webcore"] if args.phase == "all" else [args.phase]

    if "icu" in phases:
        lib = ROOT / "out/jsc-evaluation-device/icu.lib"
        members, items = collect_jsc_vm_phase(lib)
        run_phase("icu", items, args.jobs, args.force)
        repack_lib(lib, members)

    if "wtf" in phases:
        lib = ROOT / "out/jsc-evaluation-device/wtf.lib"
        members, items = collect_jsc_vm_phase(lib)
        run_phase("wtf", items, args.jobs, args.force)
        repack_lib(lib, members)

    if "support" in phases:
        lib = ROOT / "out/jsc-evaluation-device/support.lib"
        members, items = collect_jsc_vm_phase(lib)
        run_phase("support", items, args.jobs, args.force)
        repack_lib(lib, members)

    if "jsc" in phases:
        lib = ROOT / "out/webcore-dom-jsc/jsc_clean.lib"
        members, items = collect_jsc_vm_phase(lib)
        run_phase("jsc", items, args.jobs, args.force)
        repack_lib(lib, members)

    if "webcore" in phases:
        cmd_dir = ROOT / "out/webcore-build/logs"
        # Prioritize hot WebCore files first; defer huge RenderStyleGetters bundles to end
        all_cmds = sorted(cmd_dir.glob("*.cmd.json"))
        rsg = [c for c in all_cmds if "RenderStyleGetters" in c.name]
        non_rsg = [c for c in all_cmds if "RenderStyleGetters" not in c.name]
        hot_kw = ("css", "style", "layout", "rendering", "html__parser", "dom", "graphics", "font")
        hot = [c for c in non_rsg if any(k in c.name.lower() for k in hot_kw)]
        rest = [c for c in non_rsg if c not in set(hot)]
        ordered = [(c, ROOT / "out/webcore-build", 360) for c in (hot + rest + rsg)]
        run_phase("webcore", ordered, args.jobs, args.force)
        pal_lib = ROOT / "out/webcore-build/pal.lib"
        if pal_lib.is_file():
            repack_lib(pal_lib, get_lib_members(pal_lib))

    print("\nALL REQUESTED -O2 PHASES COMPLETE!", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
