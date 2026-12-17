# Initial JavaScriptCore configuration contract for Xbox 360.
# Use as a CMake preload cache (-C) after the Xbox platform/toolchain layer exists.
# This file does not make upstream WebKit cross-compile by itself.
set(PORT JSCOnly CACHE STRING "WebKit port" FORCE)
set(ENABLE_STATIC_JSC ON CACHE BOOL "Build JavaScriptCore statically" FORCE)
set(EVENT_LOOP_TYPE Generic CACHE STRING "JSC event loop" FORCE)

# PPC32 bring-up starts in the CLoop interpreter. Keep all executable-code tiers off.
set(ENABLE_C_LOOP ON CACHE BOOL "Use CLoop" FORCE)
set(ENABLE_JIT OFF CACHE BOOL "Disable baseline JIT" FORCE)
set(ENABLE_DFG_JIT OFF CACHE BOOL "Disable DFG JIT" FORCE)
set(ENABLE_FTL_JIT OFF CACHE BOOL "Disable FTL JIT" FORCE)
set(ENABLE_SAMPLING_PROFILER OFF CACHE BOOL "CLoop conflicts with sampling profiler" FORCE)
set(ENABLE_WEBASSEMBLY OFF CACHE BOOL "Defer WebAssembly during CLoop bring-up" FORCE)
set(ENABLE_WEBASSEMBLY_BBQJIT OFF CACHE BOOL "No Wasm JIT" FORCE)
set(ENABLE_WEBASSEMBLY_OMGJIT OFF CACHE BOOL "No Wasm JIT" FORCE)

set(ENABLE_REMOTE_INSPECTOR OFF CACHE BOOL "Defer remote inspector" FORCE)
set(ENABLE_JSC_GLIB_API OFF CACHE BOOL "No GLib API on Xbox" FORCE)
set(USE_LIBBACKTRACE OFF CACHE BOOL "No libbacktrace dependency" FORCE)

# Upstream's fallback policy for unsupported 32-bit CPUs is system malloc.
# Keep that explicit until the Xbox VM/bmalloc contract is device-proven.
set(USE_SYSTEM_MALLOC ON CACHE BOOL "Use system allocator during initial bring-up" FORCE)
set(USE_MIMALLOC OFF CACHE BOOL "Do not add a second allocator port yet" FORCE)
