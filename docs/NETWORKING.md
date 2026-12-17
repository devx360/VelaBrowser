# Networking & TLS Contract (Xbox 360)

## Active Stack
- **HTTP/HTTPS Client:** `libcurl 8.11.1` + `BoringSSL` (TLS 1.3) + `nghttp2 1.64.0` (HTTP/2) + `zlib 1.3.1` + `brotli 1.1.0` + `doh.c` (DNS-over-HTTPS) + `socks.c` (SOCKS5h / HTTP / HTTPS proxy).
- **Transport Backend:** XNet IPv4 sockets (`platform/xbox360/network/xbox_curl_xnet.cpp`, `xnet_sync_socket.cpp`, `xbox_https_client.c`).
- **Privacy & Tunneling:** Optional TLS `ClientHello` 2-byte SNI split inside `xc_curl_send()` for DPI bypass, plus WireGuard/WARP crypto tunnel (`game:\wireguard.conf`, X25519 + ChaCha20-Poly1305).
- **WebRTC:** Live XNet UDP + STUN + BoringSSL DTLS 1.2 + `libsrtp 2.6.0` (`platform/xbox360/network/xbox_webrtc_net.cpp`).

## Platform Constraints to Preserve
- **Socket Ownership:** Sockets belong to the networking worker thread (Core 2); the UI thread never closes a live socket belonging to another thread.
- **Blocking Connect:** `connect()` is intentionally blocking (`FIONBIO` non-blocking connect triggered `10065 WSAEHOSTUNREACH` on retail Xbox 360 hardware).
- **`SO_MARKINSECURE` (`0x5801`):** Used solely for retail XNet external socket policy; it does **not** disable TLS certificate verification.
- **XEX Privileges:** External socket privilege (`6`) is verified at link time; `XBDM` imports are forbidden.
- **Certificate Verification:** BoringSSL validates against `game:\cacert.pem` using native entropy, thread locks, and system clock. Never work around TLS failures with `VERIFY_NONE`.
- **Cookie & Cache Persistence:** Cookies persist atomically to FATX (`xbox_cookie_jar.c`); HTTP subresources cache to `game:\cache\c_<hash>.vch` (`VCH1`).
