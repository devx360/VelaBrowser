"""Repack webcore_0..3.lib from the newly -O2 compiled WebCore object files."""
from __future__ import annotations

import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
STAGE4 = ROOT / "out/webcore-static-html"
STATE = ROOT / "out/o2-state"


def main() -> int:
    STATE.mkdir(parents=True, exist_ok=True)
    libexe = str(XDK / "bin/win32/lib.exe")
    for i in range(4):
        lp = STAGE4 / f"webcore_{i}.lib"
        old_mb = lp.stat().st_size / 1048576
        out = subprocess.check_output([libexe, "/NOLOGO", "/LIST", str(lp)], text=True, errors="replace")
        raw_members = [l.strip() for l in out.splitlines() if l.strip()]
        members = []
        missing = []
        for m in raw_members:
            p = Path(m)
            if p.is_file():
                members.append(str(p.resolve()))
            elif (ROOT.parent / m).is_file():
                members.append(str((ROOT.parent / m).resolve()))
            elif (ROOT / m).is_file():
                members.append(str((ROOT / m).resolve()))
            else:
                missing.append(m)
        if missing:
            print(f"webcore_{i}.lib: MISSING {len(missing)} objs (e.g. {missing[:2]})", flush=True)
            return 1
        rsp = STATE / f"webcore_{i}.repack.rsp"
        rsp.write_text("\n".join(f'"{m}"' for m in members) + "\n", encoding="utf-8")
        tmp = lp.with_suffix(".tmp.lib")
        r = subprocess.run([libexe, "/NOLOGO", f"/OUT:{tmp}", f"@{rsp}"],
                           cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        if r.returncode != 0:
            print(f"FAIL webcore_{i}.lib:\n{r.stdout[-1200:]}", flush=True)
            return 1
        os.replace(tmp, lp)
        new_mb = lp.stat().st_size / 1048576
        print(f"REPACKED webcore_{i}.lib: {len(members)} objs | {old_mb:.1f} MB -> {new_mb:.1f} MB", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
