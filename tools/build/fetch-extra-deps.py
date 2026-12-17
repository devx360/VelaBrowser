"""Automatically download and extract remaining C/C++ third-party sources into out/graphics-src/."""
from __future__ import annotations

import argparse
import io
from pathlib import Path
import shutil
import tarfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[2]
GFX_SRC = ROOT / "out/graphics-src"
DEPTH = GFX_SRC / "depth"
CODECS = GFX_SRC / "codecs"
DL = GFX_SRC / "downloads"

# (target_dir, url, archive_type, strip_prefix)
ARCHIVES: list[tuple[Path, str, str, str]] = [
    (GFX_SRC / "brotli-1.1.0", "https://github.com/google/brotli/archive/refs/tags/v1.1.0.tar.gz", "tar.gz", "brotli-1.1.0"),
    (GFX_SRC / "libwebp-1.4.0", "https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.4.0.tar.gz", "tar.gz", "libwebp-1.4.0"),
    (GFX_SRC / "libxml2-2.13.5", "https://download.gnome.org/sources/libxml2/2.13/libxml2-2.13.5.tar.xz", "tar.xz", "libxml2-2.13.5"),
    (GFX_SRC / "nghttp2-1.64.0", "https://github.com/nghttp2/nghttp2/releases/download/v1.64.0/nghttp2-1.64.0.tar.gz", "tar.gz", "nghttp2-1.64.0"),
    (GFX_SRC / "woff2-1.0.2", "https://github.com/google/woff2/archive/refs/tags/v1.0.2.tar.gz", "tar.gz", "woff2-1.0.2"),
    (GFX_SRC / "wasm3", "https://github.com/wasm3/wasm3/archive/refs/tags/v0.5.0.tar.gz", "tar.gz", "wasm3-0.5.0"),
    (DEPTH / "curl-8.11.1", "https://github.com/curl/curl/releases/download/curl-8_11_1/curl-8.11.1.tar.gz", "tar.gz", "curl-8.11.1"),
    (DEPTH / "dav1d-1.4.3", "https://code.videolan.org/videolan/dav1d/-/archive/1.4.3/dav1d-1.4.3.tar.gz", "tar.gz", "dav1d-1.4.3"),
    (DEPTH / "FFmpeg-n7.1", "https://github.com/FFmpeg/FFmpeg/archive/refs/tags/n7.1.tar.gz", "tar.gz", "FFmpeg-n7.1"),
    (DEPTH / "libsrtp-2.6.0", "https://github.com/cisco/libsrtp/archive/refs/tags/v2.6.0.tar.gz", "tar.gz", "libsrtp-2.6.0"),
    (DEPTH / "nghttp3-1.6.0", "https://github.com/ngtcp2/nghttp3/releases/download/v1.6.0/nghttp3-1.6.0.tar.gz", "tar.gz", "nghttp3-1.6.0"),
    (DEPTH / "ngtcp2-1.9.1", "https://github.com/ngtcp2/ngtcp2/releases/download/v1.9.1/ngtcp2-1.9.1.tar.gz", "tar.gz", "ngtcp2-1.9.1"),
    (DEPTH / "usrsctp-master", "https://github.com/sctplab/usrsctp/archive/refs/heads/master.zip", "zip", "usrsctp-master"),
    (CODECS / "faad2-2.11.1", "https://github.com/knik0/faad2/archive/refs/tags/2.11.1.tar.gz", "tar.gz", "faad2-2.11.1"),
    (CODECS / "libvpx-1.14.1", "https://github.com/webmproject/libvpx/archive/refs/tags/v1.14.1.tar.gz", "tar.gz", "libvpx-1.14.1"),
    (CODECS / "openh264-2.4.1", "https://github.com/cisco/openh264/archive/refs/tags/v2.4.1.tar.gz", "tar.gz", "openh264-2.4.1"),
    (CODECS / "opus-1.5.2", "https://github.com/xiph/opus/releases/download/v1.5.2/opus-1.5.2.tar.gz", "tar.gz", "opus-1.5.2"),
    (CODECS / "minimp4-master", "https://github.com/lieff/minimp4/archive/refs/heads/master.zip", "zip", "minimp4-master"),
    (CODECS / "nestegg-master", "https://github.com/kinetiknz/nestegg/archive/refs/heads/master.zip", "zip", "nestegg-master"),
]

# Single-file headers and sqlite3 amalgamation
SINGLE_FILES: list[tuple[Path, str]] = [
    (GFX_SRC / "stb/stb_image.h", "https://raw.githubusercontent.com/nothings/stb/master/stb_image.h"),
    (GFX_SRC / "media/dr_mp3.h", "https://raw.githubusercontent.com/mackron/dr_libs/master/dr_mp3.h"),
    (GFX_SRC / "media/pl_mpeg.h", "https://raw.githubusercontent.com/phoboslab/pl_mpeg/master/pl_mpeg.h"),
]

SQLITE_ZIP_URL = "https://www.sqlite.org/2024/sqlite-amalgamation-3470200.zip"


def download_bytes(url: str) -> bytes:
    req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
    with urllib.request.urlopen(req, timeout=120) as resp:
        return resp.read()


def extract_archive(data: bytes, kind: str, target_dir: Path, strip_prefix: str) -> None:
    tmp_parent = target_dir.parent / (".tmp_" + target_dir.name)
    if tmp_parent.exists():
        shutil.rmtree(tmp_parent)
    tmp_parent.mkdir(parents=True, exist_ok=True)
    if kind == "zip":
        with zipfile.ZipFile(io.BytesIO(data)) as zf:
            zf.extractall(tmp_parent)
    else:
        mode = "r:xz" if kind == "tar.xz" else "r:gz"
        with tarfile.open(fileobj=io.BytesIO(data), mode=mode) as tf:
            tf.extractall(tmp_parent)
    extracted = tmp_parent / strip_prefix
    if not extracted.exists():
        # Fall back to the single top-level directory if present
        subs = [p for p in tmp_parent.iterdir() if p.is_dir()]
        if len(subs) == 1:
            extracted = subs[0]
        else:
            raise RuntimeError(f"Expected {strip_prefix} inside archive for {target_dir}")
    target_dir.parent.mkdir(parents=True, exist_ok=True)
    shutil.move(str(extracted), str(target_dir))
    shutil.rmtree(tmp_parent, ignore_errors=True)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dry-run", action="store_true", help="Check existing paths without downloading.")
    args = ap.parse_args()

    DL.mkdir(parents=True, exist_ok=True)

    for target_dir, url, kind, prefix in ARCHIVES:
        if target_dir.is_dir() and any(target_dir.iterdir()):
            print(f"SKIP (exists) {target_dir.relative_to(ROOT)}", flush=True)
            continue
        if args.dry_run:
            print(f"MISSING       {target_dir.relative_to(ROOT)} <- {url}", flush=True)
            continue
        print(f"FETCH         {target_dir.relative_to(ROOT)} <- {url}", flush=True)
        extract_archive(download_bytes(url), kind, target_dir, prefix)

    sqlite_dir = GFX_SRC / "sqlite3"
    if (sqlite_dir / "sqlite3.c").is_file() and (sqlite_dir / "sqlite3.h").is_file():
        print(f"SKIP (exists) {sqlite_dir.relative_to(ROOT)}", flush=True)
    elif args.dry_run:
        print(f"MISSING       {sqlite_dir.relative_to(ROOT)} <- {SQLITE_ZIP_URL}", flush=True)
    else:
        print(f"FETCH         {sqlite_dir.relative_to(ROOT)} <- {SQLITE_ZIP_URL}", flush=True)
        extract_archive(download_bytes(SQLITE_ZIP_URL), "zip", sqlite_dir, "sqlite-amalgamation-3470200")

    for dest, url in SINGLE_FILES:
        if dest.is_file():
            print(f"SKIP (exists) {dest.relative_to(ROOT)}", flush=True)
            continue
        if args.dry_run:
            print(f"MISSING       {dest.relative_to(ROOT)} <- {url}", flush=True)
            continue
        print(f"FETCH         {dest.relative_to(ROOT)} <- {url}", flush=True)
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(download_bytes(url))

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
