"""Recompile all COFF members in wtf.lib, icu.lib, support.lib, and pal.lib that contain
Xbox 360 PPC32BE upper32_rc1 (op=30, Rc=1) or ldu/stdu (op=58/62, sub=1) hazards,
using current xbox360-clang.cfg at -O2 (--jobs 2), then cleanly replace them in their .lib archives.
"""
from __future__ import annotations

import concurrent.futures
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
LIB_EXE = XDK / "bin/win32/lib.exe"
CFG_PATH = ROOT / "tools/build/xbox360-clang.cfg"

spec = importlib.util.spec_from_file_location("aud", str(ROOT / "tools/build/audit-ppc32be-binary.py"))
aud = importlib.util.module_from_spec(spec)
spec.loader.exec_module(aud)


def remap_arg(a: str) -> str:
    a = re.sub(r"[cC]:\\Users\\dev\\Desktop\\XenoWebKit\\xenowebkit", lambda _: str(ROOT), a)
    a = re.sub(r"[cC]:/Users/dev/Desktop/XenoWebKit/xenowebkit", lambda _: str(ROOT).replace("\\", "/"), a)
    return a


def find_cmd_json(obj_stem: str) -> Path | None:
    for p in (
        ROOT / "out/jsc-vm/logs" / f"{obj_stem}.command.json",
        ROOT / "out/webcore-build/logs" / f"{obj_stem}.cmd.json",
    ):
        if p.is_file():
            return p
    return None


def main() -> int:
    targets = [
        ROOT / "out/jsc-evaluation-device/wtf.lib",
        ROOT / "out/jsc-evaluation-device/icu.lib",
        ROOT / "out/jsc-evaluation-device/support.lib",
        ROOT / "out/webcore-build/pal.lib",
    ]
    lib_to_members: dict[Path, list[tuple[str, Path, Path]]] = {}
    for lib in targets:
        if not lib.is_file():
            continue
        f2 = {"upper32_rc1": [], "ldu_stdu": [], "vmx128_unsupported": [], "merged_globals": []}
        aud.scan_archive(lib, f2)
        bad_labels = sorted({lbl for lbl, _ in f2["upper32_rc1"] + f2["ldu_stdu"]})
        items = []
        for lbl in bad_labels:
            # lbl is "wtf.lib(C:\...\WTF__foo.obj)"
            m = re.match(r"^[^\(]+\((.+)\)$", lbl)
            if not m:
                continue
            member_name = m.group(1)
            stem = Path(member_name).stem
            cmd_json = find_cmd_json(stem)
            if not cmd_json:
                print(f"SKIP (no cmd.json): {lbl}")
                continue
            out_obj = Path(remap_arg(member_name))
            items.append((member_name, out_obj, cmd_json))
        if items:
            lib_to_members[lib] = items
            print(f"{lib.name}: {len(items)} objects to recompile")

    all_jobs = [(lib, mname, out_obj, cj) for lib, lst in lib_to_members.items() for (mname, out_obj, cj) in lst]
    if not all_jobs:
        print("NOTHING TO RECOMPILE!")
        return 0

    def compile_job(job):
        lib, mname, out_obj, cj = job
        raw = json.loads(cj.read_text(encoding="utf-8"))
        cmd = raw["command"] if isinstance(raw, dict) and "command" in raw else raw
        cmd = [remap_arg(a) for a in cmd]
        cmd = ["-O2" if a in ("-O0", "-O1", "-Os", "-Oz") else a for a in cmd]
        if not any(a.startswith("--config=") for a in cmd):
            cmd.insert(1, f"--config={CFG_PATH}")
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        if r.returncode != 0:
            return (lib, mname, out_obj, r.returncode, r.stdout[:400])
        # Verify the freshly compiled obj
        fchk = {"upper32_rc1": [], "ldu_stdu": [], "vmx128_unsupported": [], "merged_globals": []}
        aud.scan_coff_bytes(out_obj.read_bytes(), out_obj.name, fchk)
        rem = len(fchk["upper32_rc1"]) + len(fchk["ldu_stdu"])
        return (lib, mname, out_obj, 0, f"rem={rem}")

    print(f"Recompiling {len(all_jobs)} objects at -O2 with --jobs 2...", flush=True)
    rebuilt_by_lib: dict[Path, list[tuple[str, Path]]] = {}
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as ex:
        for lib, mname, out_obj, rc, msg in ex.map(compile_job, all_jobs):
            if rc == 0:
                rebuilt_by_lib.setdefault(lib, []).append((mname, out_obj))
            else:
                failed += 1
                print(f"FAIL {out_obj.name}: {msg}", flush=True)

    print(f"Compiled: {sum(len(v) for v in rebuilt_by_lib.values())}/{len(all_jobs)} OK, failed={failed}", flush=True)

    for lib, pairs in rebuilt_by_lib.items():
        print(f"Repacking {lib.name} ({len(pairs)} members)...", flush=True)
        for mname, _ in pairs:
            subprocess.run([str(LIB_EXE), "/NOLOGO", f"/REMOVE:{mname}", str(lib)],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        add_cmd = [str(LIB_EXE), "/NOLOGO", str(lib)] + [str(o) for _, o in pairs]
        r = subprocess.run(add_cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        print(f"  repack {lib.name}: rc={r.returncode}", flush=True)
        if r.returncode != 0:
            print(r.stdout[:400])
            return 1

    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
