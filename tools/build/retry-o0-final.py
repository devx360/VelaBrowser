"""Final --jobs 1 (zero-swap, generous timeout) -O2 retry pass for all remaining KEEP_O0 files."""
from __future__ import annotations

import json
import os
from pathlib import Path
import re
import subprocess
import time

ROOT = Path(__file__).resolve().parents[2]
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
STATE_DIR = ROOT / "out/o2-state"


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


def strip_opt_flags(cmd: list[str]) -> list[str]:
    return [a for a in cmd if not re.fullmatch(r"-O[0123sz]", a) and a != "-DRELEASE_WITHOUT_OPTIMIZATIONS=1"]


def build_cmd(base_cmd: list[str], extra: list[str], out_obj: Path) -> list[str]:
    cmd = [remap_arg(a) for a in strip_opt_flags(base_cmd)]
    c_idx = cmd.index("-c")
    for f in reversed(extra):
        cmd.insert(c_idx, f)
    cmd[cmd.index("-o") + 1] = str(out_obj)
    return cmd


def get_lib_members(lib_path: Path) -> list[Path]:
    out = subprocess.check_output(
        [str(XDK / "bin/win32/lib.exe"), "/NOLOGO", "/LIST", str(lib_path)],
        cwd=ROOT, text=True, errors="replace",
    )
    return [Path(l.strip()) for l in out.splitlines() if l.strip()]


def repack_lib(lib_path: Path, members: list[Path]) -> None:
    rsp = STATE_DIR / (lib_path.stem + ".repack.rsp")
    rsp.write_text("\n".join(f'"{m}"' for m in members) + "\n", encoding="utf-8")
    tmp = lib_path.with_suffix(".tmp.lib")
    r = subprocess.run([str(XDK / "bin/win32/lib.exe"), "/NOLOGO", f"/OUT:{tmp}", f"@{rsp}"],
                       cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    if r.returncode != 0:
        raise RuntimeError(f"Repack failed for {lib_path}: {r.stdout[-600:]}")
    os.replace(tmp, lib_path)
    print(f"REPACKED {lib_path.name}: {lib_path.stat().st_size / 1048576:.1f} MB", flush=True)


def locate_cmd_file(phase: str, key: str) -> tuple[Path | None, Path]:
    if phase == "webcore":
        return ROOT / "out/webcore-build/logs" / key, ROOT / "out/webcore-build"
    if key == "cloop.command.json":
        return ROOT / "out/jsc-smoke-device/logs/cloop.command.json", ROOT / "out/jsc-smoke-device"
    return ROOT / "out/jsc-vm/logs" / key, ROOT / "out/jsc-vm"


def main() -> int:
    phases = [
        ("support", ROOT / "out/jsc-evaluation-device/support.lib"),
        ("jsc", ROOT / "out/webcore-dom-jsc/jsc_clean.lib"),
        ("wtf", ROOT / "out/jsc-evaluation-device/wtf.lib"),
        ("webcore", None),
    ]
    total_todo = 0
    work = []
    for phase, lib_path in phases:
        sf = STATE_DIR / f"{phase}.json"
        if not sf.is_file():
            continue
        state = json.loads(sf.read_text(encoding="utf-8"))
        k0 = [k for k, v in state.items() if v.get("level") == "KEEP_O0"]
        work.append((phase, lib_path, sf, state, k0))
        total_todo += len(k0)

    print(f"=== FINAL --jobs 1 -O2 RETRY: {total_todo} KEEP_O0 files ===", flush=True)
    idx = 0
    upgraded_total = 0

    for phase, lib_path, sf, state, keys in work:
        if not keys:
            continue
        upgraded_phase = 0
        for key in keys:
            idx += 1
            cf, cwd = locate_cmd_file(phase, key)
            if not cf or not cf.is_file():
                print(f"[{idx}/{total_todo}] SKIP missing cmd {key}", flush=True)
                continue
            orig_cmd = [remap_arg(a) for a in json.loads(cf.read_text(encoding="utf-8"))]
            obj_path = Path(orig_cmd[orig_cmd.index("-o") + 1])
            orig_sz = obj_path.stat().st_size if obj_path.is_file() else 0
            tmp_obj = obj_path.with_suffix(".o2retry.obj")

            # No time limits: let clang take as long as it needs for full -O2
            if "LowLevelInterpreter" in key:
                attempts = [
                    ("O2_NOPEEP", ["-O2", "-mllvm", "-disable-ppc-peephole"], None),
                    ("O2", ["-O2"], None),
                ]
            else:
                attempts = [
                    ("O2", ["-O2"], None),
                    ("O2_NOPEEP", ["-O2", "-mllvm", "-disable-ppc-peephole"], None),
                ]

            ok = False
            last_err = ""
            for label, extra, tmo in attempts:
                tmp_obj.unlink(missing_ok=True)
                cmd = build_cmd(orig_cmd, extra, tmp_obj)
                print(f"[{idx}/{total_todo}] START {label} (no time limit) {key}", flush=True)
                t0 = time.time()
                try:
                    r = subprocess.run(cmd, cwd=str(cwd), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                       text=True, errors="replace", timeout=tmo)
                    dt = round(time.time() - t0, 1)
                    if r.returncode == 0 and tmp_obj.is_file() and tmp_obj.read_bytes()[:2] == b"\xf2\x01":
                        new_sz = tmp_obj.stat().st_size
                        os.replace(tmp_obj, obj_path)
                        cf.write_text(json.dumps(build_cmd(orig_cmd, extra, obj_path), indent=2), encoding="utf-8")
                        state[key] = {
                            "key": key, "obj": str(obj_path), "level": label,
                            "rc": 0, "sec": dt, "old_sz": orig_sz, "new_sz": new_sz,
                        }
                        sf.write_text(json.dumps(state, indent=2), encoding="utf-8")
                        print(f"[{idx}/{total_todo}] UPGRADED {label:9} {dt:5.1f}s {orig_sz//1024}K->{new_sz//1024}K {key}", flush=True)
                        ok = True
                        upgraded_phase += 1
                        upgraded_total += 1
                        break
                    last_err = (r.stdout or "").strip().splitlines()[-1] if (r.stdout or "").strip() else f"rc={r.returncode}"
                    if "no input files" in (r.stdout or ""):
                        break
                except subprocess.TimeoutExpired:
                    tmp_obj.unlink(missing_ok=True)
                    last_err = f"TIMEOUT({tmo}s)"
                    if label == "O2":
                        continue
            tmp_obj.unlink(missing_ok=True)
            if not ok:
                print(f"[{idx}/{total_todo}] STILL_O0 {orig_sz//1024}K {key} | {last_err}", flush=True)

        if upgraded_phase > 0 and lib_path is not None:
            repack_lib(lib_path, get_lib_members(lib_path))

    print(f"\n=== FINAL RETRY COMPLETE: upgraded {upgraded_total}/{total_todo} files! ===", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
