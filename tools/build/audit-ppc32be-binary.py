"""Stage 10: Full PPC32BE Codegen & Binary Integrity Audit for VelaBrowser.

Scans all linked .lib archives and .obj files for Xbox 360 PPC32BE hardware hazards:
  1. 64-bit rotate-with-Rc=1 (op=30, Rc=1: rldicl./rldicr./rldic./rldimi./rldcl./rldcr.)
  2. 64-bit pre-inc load/store (ldu: op=58 sub=1, stdu: op=62 sub=1)
  3. Unsupported Xbox 360 VMX128 opcodes (vmladduhm op=4 xo=34, vmsumuhm op=4 xo=38, vmulouh op=4 xo=72)
  4. .L_MergedGlobals COFF symbol leaks
  5. Stray XBDM imports in VelaBrowser.exe / VelaBrowser.xex
"""
from __future__ import annotations

import os
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parents[2]


def scan_coff_bytes(data: bytes, label: str, findings: dict[str, list[tuple[str, int]]]) -> None:
    if len(data) < 20 or data[:2] != b"\xf2\x01":
        return
    nsec = struct.unpack_from("<H", data, 2)[0]
    sym_ptr = struct.unpack_from("<I", data, 8)[0]
    nsyms = struct.unpack_from("<I", data, 12)[0]
    opt_sz = struct.unpack_from("<H", data, 16)[0]
    off = 20 + opt_sz

    rc1_cnt = 0
    ldu_stdu_cnt = 0
    vmx_bad_cnt = 0
    for _ in range(nsec):
        if off + 40 > len(data):
            break
        chars = struct.unpack_from("<I", data, off + 36)[0]
        if chars & 0x20:  # IMAGE_SCN_CNT_CODE
            sz = struct.unpack_from("<I", data, off + 16)[0]
            ptr = struct.unpack_from("<I", data, off + 20)[0]
            end = min(len(data), ptr + (sz & ~3))
            for pos in range(ptr, end, 4):
                w = struct.unpack_from(">I", data, pos)[0]
                op = w >> 26
                if op == 30 and (w & 1):
                    rc1_cnt += 1
                elif (op == 58 or op == 62) and (w & 3) == 1:
                    ldu_stdu_cnt += 1
                elif op == 4:
                    xo = w & 0x7FF
                    if xo in (34, 38, 72):
                        vmx_bad_cnt += 1
        off += 40

    merged_cnt = 0
    if sym_ptr and nsyms:
        str_off = sym_ptr + nsyms * 18
        if str_off + 4 <= len(data):
            if b".L_MergedGlobals" in data[str_off:]:
                merged_cnt = data[str_off:].count(b".L_MergedGlobals")

    if rc1_cnt:
        findings["upper32_rc1"].append((label, rc1_cnt))
    if ldu_stdu_cnt:
        findings["ldu_stdu"].append((label, ldu_stdu_cnt))
    if vmx_bad_cnt:
        findings["vmx128_unsupported"].append((label, vmx_bad_cnt))
    if merged_cnt:
        findings["merged_globals"].append((label, merged_cnt))


def scan_archive(lib_path: Path, findings: dict[str, list[tuple[str, int]]]) -> int:
    data = lib_path.read_bytes()
    if not data.startswith(b"!<arch>\n"):
        return 0
    pos = 8
    longnames = b""
    members = 0
    while pos + 60 <= len(data):
        hdr = data[pos : pos + 60]
        name_raw = hdr[:16].decode("latin-1").strip()
        try:
            size = int(hdr[48:58].decode("latin-1").strip())
        except ValueError:
            break
        body_start = pos + 60
        body_end = body_start + size
        if body_end > len(data):
            break
        body = data[body_start:body_end]
        if name_raw == "//":
            longnames = body
        elif name_raw not in ("/", "/SYM64/"):
            if name_raw.startswith("/") and name_raw[1:].isdigit():
                idx = int(name_raw[1:])
                nul = longnames.find(b"\x00", idx)
                slash = longnames.find(b"/", idx)
                end_n = min(x for x in (nul, slash, len(longnames)) if x >= 0)
                mname = longnames[idx:end_n].decode("latin-1", errors="replace")
            else:
                mname = name_raw.rstrip("/")
            if body[:2] == b"\xf2\x01":
                members += 1
                scan_coff_bytes(body, f"{lib_path.name}({mname})", findings)
        pos = body_end + (body_end & 1)
    return members


def main() -> int:
    findings: dict[str, list[tuple[str, int]]] = {
        "upper32_rc1": [],
        "ldu_stdu": [],
        "vmx128_unsupported": [],
        "merged_globals": [],
    }
    lib_dirs = [
        ROOT / "out/jsc-evaluation-device",
        ROOT / "out/boringssl-full",
        ROOT / "out/graphics-build",
        ROOT / "out/webcore-build",
    ]
    skip_unused_libs = {"jsc.lib"}  # link-webcore-browser.py links jsc_clean.lib, not jsc.lib
    total_libs = 0
    total_members = 0
    for d in lib_dirs:
        if not d.is_dir():
            continue
        for lib in sorted(d.glob("*.lib")):
            if lib.name in skip_unused_libs:
                continue
            total_libs += 1
            f2: dict[str, list[tuple[str, int]]] = {k: [] for k in findings}
            n = scan_archive(lib, f2)
            total_members += n
            summary = {k: len(v) for k, v in f2.items() if v}
            print(f"  LIB {lib.name:30s} ({n:4d} objs): {summary if summary else 'CLEAN'}")
            for k in findings:
                findings[k].extend(f2[k])

    obj_dirs = [
        ROOT / "out/webcore-browser",
    ]
    total_objs = 0
    for d in obj_dirs:
        if not d.is_dir():
            continue
        for obj in sorted(d.glob("*.obj")):
            total_objs += 1
            scan_coff_bytes(obj.read_bytes(), obj.name, findings)

    xex = ROOT / "out/webcore-browser/VelaBrowser.xex"
    exe = ROOT / "out/webcore-browser/VelaBrowser.exe"
    xbdm_hits = 0
    for binp in (xex, exe):
        if binp.is_file():
            raw = binp.read_bytes().lower()
            if b"xbdm.xex" in raw or b"xbdm.dll" in raw:
                xbdm_hits += 1

    print(f"AUDITED: {total_libs} .lib archives ({total_members} COFF members) + {total_objs} standalone .obj files")
    for k, items in findings.items():
        print(f"  {k}: {len(items)} files ({sum(c for _, c in items)} hits)")
        for lbl, c in items[:20]:
            print(f"    - {lbl}: {c}")
    print(f"  xbdm_imports: {xbdm_hits}")

    total_bad = sum(len(v) for v in findings.values()) + xbdm_hits
    print(f"AUDIT_RESULT: {'CLEAN (0 hazards)' if total_bad == 0 else f'{total_bad} files need attention'}")
    return 0 if total_bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
