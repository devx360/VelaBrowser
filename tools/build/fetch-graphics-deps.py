"""Fetch and extract pinned Stage 3 graphics dependencies (zlib, FreeType, Pixman, Cairo, DejaVu Sans)."""
from __future__ import annotations

import hashlib
import json
from pathlib import Path
import shutil
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "out/graphics-src"
DL = OUT / "downloads"
FONTS_OUT = ROOT / "resources/fonts"

PACKAGES = {
    "zlib": {
        "version": "1.3.1",
        "url": "https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz",
        "archive": "zlib-1.3.1.tar.gz",
        "dir": "zlib-1.3.1",
        "license": "zlib License",
    },
    "freetype": {
        "version": "2.13.3",
        "url": "https://download.savannah.gnu.org/releases/freetype/freetype-2.13.3.tar.gz",
        "archive": "freetype-2.13.3.tar.gz",
        "dir": "freetype-2.13.3",
        "license": "FreeType License (FTL) / GPLv2",
    },
    "pixman": {
        "version": "0.44.2",
        "url": "https://www.cairographics.org/releases/pixman-0.44.2.tar.gz",
        "archive": "pixman-0.44.2.tar.gz",
        "dir": "pixman-0.44.2",
        "license": "MIT",
    },
    "cairo": {
        "version": "1.18.2",
        "url": "https://www.cairographics.org/releases/cairo-1.18.2.tar.xz",
        "archive": "cairo-1.18.2.tar.xz",
        "dir": "cairo-1.18.2",
        "license": "LGPL-2.1 / MPL-1.1",
    },
    "harfbuzz": {
        "version": "10.1.0",
        "url": "https://github.com/harfbuzz/harfbuzz/releases/download/10.1.0/harfbuzz-10.1.0.tar.xz",
        "archive": "harfbuzz-10.1.0.tar.xz",
        "dir": "harfbuzz-10.1.0",
        "license": "MIT",
    },
    "dejavu-fonts": {
        "version": "2.37",
        "url": "https://github.com/dejavu-fonts/dejavu-fonts/releases/download/version_2_37/dejavu-fonts-ttf-2.37.tar.bz2",
        "archive": "dejavu-fonts-ttf-2.37.tar.bz2",
        "dir": "dejavu-fonts-ttf-2.37",
        "license": "Bitstream Vera / Arev / Public Domain",
    },
}


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(1 << 20):
            h.update(chunk)
    return h.hexdigest()


def download(url: str, dest: Path) -> None:
    if dest.is_file() and dest.stat().st_size > 0:
        print(f"cached {dest.name}", flush=True)
        return
    print(f"downloading {dest.name}...", flush=True)
    req = urllib.request.Request(url, headers={"User-Agent": "XenoWebKit-Fetch/1.0"})
    tmp = dest.with_suffix(dest.suffix + ".part")
    with urllib.request.urlopen(req, timeout=120) as resp, tmp.open("wb") as out:
        shutil.copyfileobj(resp, out)
    tmp.replace(dest)


def extract(archive: Path, target_dir: Path) -> None:
    if target_dir.is_dir():
        print(f"extracted {target_dir.name}", flush=True)
        return
    print(f"extracting {archive.name}...", flush=True)
    with tarfile.open(archive, "r:*") as tf:
        tf.extractall(OUT, filter="data")


def main() -> int:
    DL.mkdir(parents=True, exist_ok=True)
    FONTS_OUT.mkdir(parents=True, exist_ok=True)
    manifest = {}
    for name, info in PACKAGES.items():
        archive = DL / info["archive"]
        download(info["url"], archive)
        digest = sha256_file(archive)
        extract(archive, OUT / info["dir"])
        manifest[name] = {**info, "sha256": digest, "bytes": archive.stat().st_size}
        print(f"OK {name} {info['version']} sha256={digest[:16]}...", flush=True)

    font_src = OUT / "dejavu-fonts-ttf-2.37"
    for fname in ("DejaVuSans.ttf", "DejaVuSans-Bold.ttf", "DejaVuSansMono.ttf"):
        shutil.copy2(font_src / "ttf" / fname, FONTS_OUT / fname)
    shutil.copy2(font_src / "LICENSE", FONTS_OUT / "DEJAVU-LICENSE.txt")
    (FONTS_OUT / "FETCH.json").write_text(json.dumps({
        "source": manifest["dejavu-fonts"]["url"],
        "version": manifest["dejavu-fonts"]["version"],
        "archiveSHA256": manifest["dejavu-fonts"]["sha256"],
        "DejaVuSansSHA256": sha256_file(FONTS_OUT / "DejaVuSans.ttf"),
        "license": manifest["dejavu-fonts"]["license"],
    }, indent=2) + "\n", encoding="utf-8")

    (OUT / "FETCH.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print("All Stage 3 graphics sources ready in:", OUT)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
