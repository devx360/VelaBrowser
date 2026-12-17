# Xbox 360 BoringSSL Patch

Upstream pin: `5298ef99bf2b2d77600b3bb74dd572027bf495be` (pinned HTTPS dependency).  
`xbox360.patch` is the diff across 27 files against the full upstream source tree.

`source-hashes.json` stores the SHA-256 digests of both upstream and patched contents (UTF-8, normalized LF) for every modified file. `stage-boringssl-full.py` verifies the upstream pin, baseline hashes, clean patch application, and resulting hashes. All upstream patent and license notices are preserved.

Device verification (2026-10-10): EC 45/45, CTR-DRBG 1200/1200; live TLS 1.3 HTML downloads from Example.com, Wikipedia, and YouTube succeeded.
