# Memory Budget (Xbox 360 — 512 MB Unified RAM)

The Xbox 360 provides **512 MiB of unified RAM** shared between CPU, GPU, and OS, with **no swap / pagefile**.

## Observed Real-Hardware Footprint
- **At Boot (`about:home`):** ~316 MiB free physical RAM (~196 MiB consumed by OS/driver reserve, 89 MB `VelaBrowser.xex`, 30 MB `icudt74b.dat`, base fonts, and D3D9 surfaces).
- **Available Web Budget:** ~280–316 MiB for all active DOM, CSS, JSC heap, images, fonts, network buffers, and SQLite caches.

## Memory Protection & Caps Implemented
| Component | Cap / Strategy |
|---|---|
| `WebCore::MemoryCache` | 2 MiB dead resources / 6 MiB total (`webcore_browser_bridge.cpp`) |
| Hot Subresource RAM Cache | 8 MiB / 96 entries |
| FATX HTTP Disk Cache (`game:\cache\`) | 128 MiB / 256 files (`>=4 KB` files only, `VCH1` format) |
| Decoded Image Cap | Downscaled to max 1280px (`xbox_image_decoder.cpp`; 4K photo 48 MiB → 4.9 MiB) |
| Background Tabs | Up to 12 tabs (`XC_MAX_TABS=12`); inactive tabs sleep (URL + scroll position only) |
| Low-Memory Trim (`LOW_RAM_TRIM`) | Triggers below 64 MiB free with 15–60 s adaptive backoff cooldown |
| Full Purge (`xc_browser_engine_close_all_and_purge`) | Detaches child iframes, clears `XboxBlobRegistry`, evicts `MemoryCache` & `FontCache`, runs dual synchronous JSC Full GC + `sweepSynchronously()` + `deleteAllCode()` + `shrinkFootprintWhenIdle()`, `sqlite3_release_memory`, and `_heapmin()` |

## Known Hardware Ceiling
Heavy desktop single-page applications (such as desktop `www.youtube.com` loading >15 MB of JS/CSS bundles) can still exhaust the remaining ~300 MiB on a single tab. Mobile layouts or lightweight frontends are strongly recommended for 512 MiB consoles.
