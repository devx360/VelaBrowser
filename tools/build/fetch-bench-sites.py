"""Complete offline asset downloader for 3 rich benchmark websites:
  1. Light (Rich Article): https://en.wikipedia.org/wiki/Xbox_360
  2. Medium (Modern React SPA): https://github.com/
  3. Heavy (Polymer/ShadowDOM SPA): https://www.youtube.com/

Extracts ALL HTML href/src/srcset, inline JS/JSON asset URLs (YouTube kevlar_base, GitHub chunks),
CSS url(...) assets, and any BENCH_MISS URLs recorded in webcore-stage7.log.
"""
from __future__ import annotations

import concurrent.futures
import hashlib
import re
import urllib.parse
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BENCH_DIR = ROOT / "out/webcore-browser/bench"
LOG_PATH = ROOT / "out/webcore-browser/webcore-stage7.log"

UA_CHROME = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36"
UA_WIKI = "XenoWebKitBench/1.0 (https://github.com/xenowebkit; Xbox360-Benchmark)"

SITES = [
    ("wikipedia", "https://en.wikipedia.org/wiki/Xbox_360", UA_WIKI),
    ("github", "https://github.com/", UA_CHROME),
    ("youtube", "https://www.youtube.com/", UA_CHROME),
]

ATTR_RE = re.compile(r'''(?:href|src|data-src)\s*=\s*["']([^"'<>#\s]+)["']''', re.IGNORECASE)
SRCSET_RE = re.compile(r'''srcset\s*=\s*["']([^"']+)["']''', re.IGNORECASE)
INLINE_URL_RE = re.compile(
    r'''["'](https?://[^"'\\\s<>]+|/s/[^"'\\\s<>]+|/w/load\.php[^"'\\\s<>]+|/static/[^"'\\\s<>]+)'''
)
CSS_URL_RE = re.compile(r'''url\(\s*["']?([^"')]+)["']?\s*\)''', re.IGNORECASE)


def fetch(url: str, ua: str, referer: str | None = None, timeout: int = 12) -> tuple[int, str, bytes]:
    hdrs = {"User-Agent": ua, "Accept-Encoding": "identity"}
    if referer:
        hdrs["Referer"] = referer
    req = urllib.request.Request(url, headers=hdrs)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            ct = r.headers.get("Content-Type", "application/octet-stream").split(";")[0].strip()
            return r.status, ct, r.read()
    except Exception:
        return 0, "", b""


def looks_like_asset(u: str) -> bool:
    if any(b in u for b in ("generate_204", "gen_204", "doubleclick", "googlesyndication", "sentry", "/_private/browser/errors", "collector.github.com")):
        return False
    low = u.lower().split("?")[0]
    if low.endswith((".css", ".js", ".mjs", ".png", ".jpg", ".jpeg", ".webp", ".svg", ".gif", ".ico", ".woff2", ".woff", ".ttf")):
        return True
    if any(k in u for k in (
        "/s/_/ytmainappweb/", "/s/desktop/", "/s/player/",
        "githubassets.com/assets/", "images.ctfassets.net/",
        "fonts.googleapis.com/css", "fonts.gstatic.com/",
        "/w/load.php", "thumb.wikimedia.org/", "upload.wikimedia.org/",
        "i.ytimg.com/", "yt3.ggpht.com/",
    )):
        return True
    return False


def harvest_bench_misses() -> dict[str, list[str]]:
    misses = {"wikipedia": [], "github": [], "youtube": []}
    if not LOG_PATH.is_file():
        return misses
    cur = None
    for line in LOG_PATH.read_text(encoding="utf-8", errors="replace").splitlines():
        if "BENCH_SITE_START name=" in line:
            m = re.search(r"name=(\w+)", line)
            if m:
                cur = m.group(1)
        elif "BENCH_MISS url=" in line and cur in misses:
            u = line.split("BENCH_MISS url=", 1)[1].strip()
            if u.startswith(("http://", "https://")):
                misses[cur].append(u)
    return misses


def extract_urls(base_url: str, html_text: str, extra_urls: list[str]) -> list[str]:
    seen: set[str] = set()
    out: list[str] = []

    def add(raw: str) -> None:
        raw = raw.replace("&amp;", "&").replace("\\u002F", "/").replace("\\/", "/").strip()
        if not raw or raw.startswith(("data:", "javascript:", "mailto:", "about:", "#")):
            return
        full = urllib.parse.urljoin(base_url, raw)
        if not full.startswith(("http://", "https://")):
            return
        if full in seen or not looks_like_asset(full):
            return
        seen.add(full)
        out.append(full)

    # Prioritize stylesheets & scripts first so nothing critical is ever missed
    for m in ATTR_RE.finditer(html_text):
        add(m.group(1))
    for m in SRCSET_RE.finditer(html_text):
        for part in m.group(1).split(","):
            tok = part.strip().split(" ")[0]
            if tok:
                add(tok)
    for m in INLINE_URL_RE.finditer(html_text):
        add(m.group(1))
    for u in extra_urls:
        add(u)
    return out


def download_site(name: str, url: str, ua: str, extra_misses: list[str]) -> None:
    sdir = BENCH_DIR / name
    sdir.mkdir(parents=True, exist_ok=True)
    index_path = sdir / "index.html"
    if index_path.is_file() and index_path.stat().st_size > 10000:
        html = index_path.read_bytes()
        ct = "text/html"
        print(f"=== Updating {name} (reusing {len(html)}B index.html) ===", flush=True)
    else:
        print(f"=== Downloading {name}: {url} ===", flush=True)
        st, ct, html = fetch(url, ua, timeout=15)
        if st != 200 or not html:
            print(f"  FAILED main page: status={st}", flush=True)
            return
        index_path.write_bytes(html)

    text = html.decode("utf-8", errors="ignore")
    urls = extract_urls(url, text, extra_misses)
    print(f"  discovered {len(urls)} candidate assets (including {len(extra_misses)} prior misses)", flush=True)

    # Load existing manifest to avoid re-downloading already fetched files
    existing: dict[str, tuple[str, str]] = {}
    mpath = sdir / "manifest.txt"
    if mpath.is_file():
        for line in mpath.read_text(encoding="utf-8", errors="replace").splitlines():
            parts = line.split("\t")
            if len(parts) == 4 and parts[0] == "SUB" and (sdir / parts[3]).is_file():
                existing[parts[1]] = (parts[2], parts[3])

    todo = [u for u in urls if u not in existing]
    print(f"  already cached={len(existing)}, fetching {len(todo)} new assets...", flush=True)

    def grab(su: str):
        sst, sct, sdata = fetch(su, ua, referer=url, timeout=12)
        return su, sst, sct, sdata

    new_css_blobs: list[tuple[str, str]] = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
        for su, sst, sct, sdata in pool.map(grab, todo):
            if sst == 200 and sdata and len(sdata) <= 16 * 1024 * 1024:
                h = hashlib.md5(su.encode("utf-8")).hexdigest()[:12]
                fname = f"a_{h}.bin"
                (sdir / fname).write_bytes(sdata)
                existing[su] = (sct, fname)
                if "css" in sct.lower() or su.lower().split("?")[0].endswith(".css"):
                    new_css_blobs.append((su, sdata.decode("utf-8", errors="ignore")))

    # Pass 2: Extract font/image url(...) referenced inside downloaded CSS files
    css_sub_urls: list[str] = []
    seen_css = set(existing.keys())
    for css_url, css_text in new_css_blobs:
        for m in CSS_URL_RE.finditer(css_text):
            raw = m.group(1).strip()
            if not raw or raw.startswith(("data:", "#")):
                continue
            full = urllib.parse.urljoin(css_url, raw)
            if full.startswith(("http://", "https://")) and full not in seen_css and looks_like_asset(full):
                seen_css.add(full)
                css_sub_urls.append(full)
    if css_sub_urls:
        css_sub_urls = css_sub_urls[:80]
        print(f"  fetching {len(css_sub_urls)} CSS sub-assets (fonts/icons/bg)...", flush=True)
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
            for su, sst, sct, sdata in pool.map(grab, css_sub_urls):
                if sst == 200 and sdata and len(sdata) <= 8 * 1024 * 1024:
                    h = hashlib.md5(su.encode("utf-8")).hexdigest()[:12]
                    fname = f"c_{h}.bin"
                    (sdir / fname).write_bytes(sdata)
                    existing[su] = (sct, fname)

    manifest_lines = [f"MAIN\t{url}\t{ct}\tindex.html"]
    total_bytes = len(html)
    for su, (sct, fname) in existing.items():
        fp = sdir / fname
        if fp.is_file():
            manifest_lines.append(f"SUB\t{su}\t{sct}\t{fname}")
            total_bytes += fp.stat().st_size
    mpath.write_text("\n".join(manifest_lines) + "\n", encoding="utf-8")
    print(f"  DONE {name}: {len(existing)} assets cached, total={total_bytes/1024/1024:.2f} MB", flush=True)


def main() -> int:
    BENCH_DIR.mkdir(parents=True, exist_ok=True)
    misses = harvest_bench_misses()
    for name, url, ua in SITES:
        download_site(name, url, ua, misses.get(name, []))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
