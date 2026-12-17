"""Build minimal upstream FFmpeg 7.1 (libavutil + libavformat MP4/fMP4 + WebM/Matroska demuxers)
for Xbox 360 PPC32BE (-O2) -> out/graphics-build/libffmpeg_demux.lib.
"""
from __future__ import annotations

import concurrent.futures
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "out/graphics-src/depth/FFmpeg-n7.1"
OUT = ROOT / "out/graphics-build"
OBJ = OUT / "obj-ffmpeg"
CFG = OUT / "include/ffmpeg-cfg"
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = ROOT / "toolchain/build-msvc-clean/bin/clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

AVUTIL_SRCS = [
    "libavutil/aes.c",
    "libavutil/aes_ctr.c",
    "libavutil/avstring.c",
    "libavutil/base64.c",
    "libavutil/bprint.c",
    "libavutil/buffer.c",
    "libavutil/channel_layout.c",
    "libavutil/cpu.c",
    "libavutil/crc.c",
    "libavutil/dict.c",
    "libavutil/display.c",
    "libavutil/dovi_meta.c",
    "libavutil/encryption_info.c",
    "libavutil/error.c",
    "libavutil/eval.c",
    "libavutil/fifo.c",
    "libavutil/fixed_dsp.c",
    "libavutil/frame.c",
    "libavutil/hash.c",
    "libavutil/hdr_dynamic_metadata.c",
    "libavutil/imgutils.c",
    "libavutil/integer.c",
    "libavutil/intmath.c",
    "libavutil/lfg.c",
    "libavutil/log.c",
    "libavutil/log2_tab.c",
    "libavutil/lzo.c",
    "libavutil/mastering_display_metadata.c",
    "libavutil/mathematics.c",
    "libavutil/md5.c",
    "libavutil/mem.c",
    "libavutil/opt.c",
    "libavutil/parseutils.c",
    "libavutil/pixdesc.c",
    "libavutil/random_seed.c",
    "libavutil/rational.c",
    "libavutil/reverse.c",
    "libavutil/samplefmt.c",
    "libavutil/sha.c",
    "libavutil/side_data.c",
    "libavutil/sscanf.c",
    "libavutil/spherical.c",
    "libavutil/stereo3d.c",
    "libavutil/time.c",
    "libavutil/timecode.c",
    "libavutil/tree.c",
    "libavutil/utils.c",
    "libavutil/uuid.c",
    "libavutil/ambient_viewing_environment.c",
    "libavutil/iamf.c",
    "libavutil/detection_bbox.c",
]

AVCODEC_MIN_SRCS = [
    "libavcodec/avpacket.c",
    "libavcodec/codec_desc.c",
    "libavcodec/codec_par.c",
    "libavcodec/defs.c",
    "libavcodec/get_bits.h",  # header only, skipped below
    "libavcodec/golomb.c",
    "libavcodec/mpeg4audio.c",
    "libavcodec/mpeg4audio_sample_rates.c",
    "libavcodec/mpegaudiodata.c",
    "libavcodec/mpegaudiodecheader.c",
    "libavcodec/packet.c",
    "libavcodec/profiles.c",
    "libavcodec/raw.c",
    "libavcodec/utils.c",
    "libavcodec/vorbis_data.c",
    "libavcodec/xiph.c",
]

AVFORMAT_SRCS = [
    "libavformat/allformats.c",
    "libavformat/avformat.c",
    "libavformat/avio.c",
    "libavformat/aviobuf.c",
    "libavformat/demux.c",
    "libavformat/demux_utils.c",
    "libavformat/dovi_isom.c",
    "libavformat/dump.c",
    "libavformat/format.c",
    "libavformat/iamf.c",
    "libavformat/iamf_parse.c",
    "libavformat/iamf_reader.c",
    "libavformat/id3v1.c",
    "libavformat/id3v2.c",
    "libavformat/isom.c",
    "libavformat/isom_tags.c",
    "libavformat/matroska.c",
    "libavformat/matroskadec.c",
    "libavformat/metadata.c",
    "libavformat/mov.c",
    "libavformat/mov_chan.c",
    "libavformat/mov_esds.c",
    "libavformat/options.c",
    "libavformat/os_support.c",
    "libavformat/protocols.c",
    "libavformat/qtpalette.c",
    "libavformat/replaygain.c",
    "libavformat/riff.c",
    "libavformat/riffdec.c",
    "libavformat/rmsipr.c",
    "libavformat/seek.c",
    "libavformat/url.c",
    "libavformat/utils.c",
    "libavformat/version.c",
    "libavformat/vorbiscomment.c",
]

CONFIG_H = """\
#ifndef FFMPEG_CONFIG_H
#define FFMPEG_CONFIG_H
#define FFMPEG_CONFIGURATION "--arch=ppc --enable-small --disable-everything --enable-demuxer=mov,matroska"
#define FFMPEG_LICENSE "LGPL version 2.1 or later"
#define CONFIG_THIS_YEAR 2024
#define FFMPEG_DATADIR ""
#define AVCONV_DATADIR ""
#define CC_IDENT "clang-ppc32-xbox360"
#define OS_NAME "xbox360"
#define av_restrict restrict
#define EXTERN_PREFIX ""
#define EXTERN_ASM
#define BUILDSUF ""
#define SLIBSUF ".dll"
#define ARCH_PPC 1
#define ARCH_PPC64 0
#define ARCH_X86 0
#define ARCH_ARM 0
#define ARCH_AARCH64 0
#define HAVE_BIGENDIAN 1
#define HAVE_FAST_UNALIGNED 0
#define HAVE_FAST_64BIT 0
#define HAVE_FAST_CLZ 1
#define HAVE_SIMD_ALIGN_32 0
#define HAVE_SIMD_ALIGN_64 0
#define static_assert _Static_assert
#define HAVE_FAST_CMOV 0
#define HAVE_ALTIVEC 0
#define HAVE_VSX 0
#define HAVE_POWER8 0
#define HAVE_INLINE_ASM 0
#define HAVE_SYMVER 0
#define HAVE_THREADS 0
#define HAVE_PTHREADS 0
#define HAVE_W32THREADS 0
#define HAVE_OS2THREADS 0
#define HAVE_ATOMICS_GCC 1
#define HAVE_ATOMICS_NATIVE 1
#define HAVE_MMAP 0
#define HAVE_MEMALIGN 0
#define HAVE_POSIX_MEMALIGN 0
#define HAVE_ALIGNED_MALLOC 0
#define HAVE_GMTIME_R 0
#define HAVE_LOCALTIME_R 0
#define HAVE_NANOSLEEP 0
#define HAVE_USLEEP 0
#define HAVE_SLEEP 0
#define HAVE_GETTIMEOFDAY 0
#define HAVE_CLOCK_GETTIME 0
#define HAVE_GETHRTIME 0
#define HAVE_MACH_ABSOLUTE_TIME 0
#define HAVE_MKSTEMP 0
#define HAVE_FCNTL 0
#define HAVE_IO_H 0
#define HAVE_UNISTD_H 0
#define HAVE_SYS_TIME_H 0
#define HAVE_SYS_RESOURCE_H 0
#define HAVE_SYS_SELECT_H 0
#define HAVE_POLL_H 0
#define HAVE_WINSOCK2_H 0
#define HAVE_ARPA_INET_H 0
#define HAVE_STRERROR_R 0
#define HAVE_ISATTY 0
#define HAVE_SETMODE 0
#define HAVE_LSTAT 0
#define HAVE_ARC4RANDOM_BUF 0
#define HAVE_GETRANDOM 0
#define HAVE_BCRYPT 0
#define HAVE_CBRT 1
#define HAVE_CBRTF 1
#define HAVE_COPYSIGN 1
#define HAVE_ERF 1
#define HAVE_HYPOT 1
#define HAVE_ISFINITE 1
#define HAVE_ISINF 1
#define HAVE_ISNAN 1
#define HAVE_LDEXPF 1
#define HAVE_LLRINT 1
#define HAVE_LLRINTF 1
#define HAVE_LOG2 1
#define HAVE_LOG2F 1
#define HAVE_LOG10F 1
#define HAVE_LRINT 1
#define HAVE_LRINTF 1
#define HAVE_POWF 1
#define HAVE_RINT 1
#define HAVE_ROUND 1
#define HAVE_ROUNDF 1
#define HAVE_SINF 1
#define HAVE_TRUNC 1
#define HAVE_TRUNCF 1
#define HAVE_DOS_PATHS 1
#define HAVE_LIBC_MSVCRT 0
#define CONFIG_ZLIB 1
#define CONFIG_BZLIB 0
#define CONFIG_LZMA 0
#define CONFIG_ICONV 0
#define CONFIG_NETWORK 0
#define CONFIG_SMALL 1
#define CONFIG_SHARED 0
#define CONFIG_STATIC 1
#define CONFIG_RUNTIME_CPUDETECT 0
#define CONFIG_SAFE_BITSTREAM_READER 1
#define CONFIG_MEMORY_POISONING 0
#define CONFIG_VALGRIND_BACKTRACE 0
#define CONFIG_FTRAPV 0
#define CONFIG_LZO 1
#define CONFIG_AVUTIL 1
#define CONFIG_AVFORMAT 1
#define CONFIG_AVCODEC 0
#define CONFIG_SWRESAMPLE 0
#define CONFIG_SWSCALE 0
#define CONFIG_AVFILTER 0
#define CONFIG_AVDEVICE 0
#define CONFIG_MOV_DEMUXER 1
#define CONFIG_MATROSKA_DEMUXER 1
#define CONFIG_RIFFDEC 1
#define CONFIG_ISO_MEDIA 1
#define CONFIG_ISO_WRITER 0
#define CONFIG_DV_DEMUXER 0
#define CONFIG_MPEGTS_DEMUXER 0
#define CONFIG_OGG_DEMUXER 0
#define CONFIG_FLAC_DEMUXER 0
#define CONFIG_RTPDEC 0
#define CONFIG_GOLOMB 1
#define CONFIG_H264_PARSER 0
#define CONFIG_HEVC_PARSER 0
#define CONFIG_VP9_PARSER 0
#define CONFIG_AV1_PARSER 0
#define CONFIG_AAC_PARSER 0
#define CONFIG_OPUS_PARSER 0
#endif
"""

AVCONFIG_H = """\
#ifndef AVUTIL_AVCONFIG_H
#define AVUTIL_AVCONFIG_H
#define AV_HAVE_BIGENDIAN 1
#define AV_HAVE_FAST_UNALIGNED 0
#endif
"""

FFVERSION_H = '#define FFMPEG_VERSION "7.1-xbox360"\n'

DEMUXER_LIST_C = """\
static const FFInputFormat * const demuxer_list[] = {
    &ff_mov_demuxer,
    &ff_matroska_demuxer,
    NULL };
"""

MUXER_LIST_C = """\
static const FFOutputFormat * const muxer_list[] = {
    NULL };
"""

PROTOCOL_LIST_C = """\
static const URLProtocol * const url_protocols[] = {
    NULL };
"""


def main() -> int:
    OBJ.mkdir(parents=True, exist_ok=True)
    for sub in ("", "libavutil", "libavformat", "libavcodec"):
        (CFG / sub).mkdir(parents=True, exist_ok=True)
    (CFG / "config.h").write_text(CONFIG_H, encoding="utf-8")
    (CFG / "config_components.h").write_text(CONFIG_H, encoding="utf-8")
    (CFG / "unistd.h").write_text("#pragma once\n#include <stddef.h>\n#include <stdint.h>\ntypedef long ssize_t;\n", encoding="utf-8")
    (CFG / "windows.h").write_text(
        "#pragma once\n#include <stdint.h>\n#include <stddef.h>\n"
        "#define MAX_PATH 260\n#define CP_ACP 0\n#define CP_UTF8 65001\n#define MB_ERR_INVALID_CHARS 8\n#define WC_ERR_INVALID_CHARS 0x80\n"
        "#define MOVEFILE_REPLACE_EXISTING 1\n#define ERROR_ACCESS_DENIED 5\n"
        "typedef unsigned long DWORD;\ntypedef void* HANDLE;\ntypedef int BOOL;\n"
        "static inline DWORD GetLastError(void) { return 0; }\n"
        "static inline BOOL MoveFileExW(const wchar_t* a, const wchar_t* b, DWORD f) { (void)a;(void)b;(void)f; return 0; }\n"
        "static inline BOOL DeleteFileW(const wchar_t* a) { (void)a; return 0; }\n"
        "static inline BOOL RemoveDirectoryW(const wchar_t* a) { (void)a; return 0; }\n"
        "static inline DWORD GetFullPathNameW(const wchar_t* f, DWORD n, wchar_t* b, wchar_t** p) { (void)f;(void)n;(void)b;(void)p; return 0; }\n"
        "static inline int MultiByteToWideChar(unsigned cp, DWORD fl, const char* s, int cb, wchar_t* w, int cw) { (void)cp;(void)fl;(void)s;(void)cb;(void)w;(void)cw; return 0; }\n"
        "static inline int WideCharToMultiByte(unsigned cp, DWORD fl, const wchar_t* w, int cw, char* s, int cb, const char* d, BOOL* u) { (void)cp;(void)fl;(void)w;(void)cw;(void)s;(void)cb;(void)d;(void)u; return 0; }\n",
        encoding="utf-8",
    )
    (CFG / "libavutil/avconfig.h").write_text(AVCONFIG_H, encoding="utf-8")
    (CFG / "libavutil/ffversion.h").write_text(FFVERSION_H, encoding="utf-8")
    (CFG / "libavformat/demuxer_list.c").write_text(DEMUXER_LIST_C, encoding="utf-8")
    (CFG / "libavformat/muxer_list.c").write_text(MUXER_LIST_C, encoding="utf-8")
    (CFG / "libavformat/protocol_list.c").write_text(PROTOCOL_LIST_C, encoding="utf-8")

    cflags = [
        str(CLANG),
        "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-x", "c", "-std=gnu11", "-O2",
        "-ffreestanding", "-nostdinc",
        "-isystem", str(CLANG_INC),
        "-isystem", str(XDK / "include/xbox"),
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-I" + str(ROOT / "platform/xbox360/runtime"),
        "-I" + str(CFG),
        "-I" + str(SRC),
        "-I" + str(ROOT / "out/graphics-src/zlib-1.3.1"),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG", "-DHAVE_AV_CONFIG_H",
        "-D_ISOC99_SOURCE", "-D_FILE_OFFSET_BITS=64",
        "-fms-extensions", "-fshort-wchar",
        "-fno-function-sections", "-fno-data-sections",
        "-include", str(ROOT / "platform/xbox360/runtime/c99_api.h"),
        "-include", str(CFG / "config.h"),
        "-Wno-everything",
    ]

    all_srcs = [s for s in (AVUTIL_SRCS + AVCODEC_MIN_SRCS + AVFORMAT_SRCS) if s.endswith(".c") and (SRC / s).is_file()]
    print(f"Compiling {len(all_srcs)} FFmpeg 7.1 C files (--jobs 2)...", flush=True)

    def compile_one(rel: str):
        src = SRC / rel
        obj = OBJ / (rel.replace("/", "__").replace(".", "_") + ".obj")
        if obj.is_file() and obj.stat().st_mtime_ns >= src.stat().st_mtime_ns:
            return (rel, obj, 0, "")
        r = subprocess.run([*cflags, "-c", str(src), "-o", str(obj)], cwd=ROOT, capture_output=True, text=True, errors="replace")
        return (rel, obj, r.returncode, r.stderr[:1200] if r.returncode != 0 else "")

    objs = []
    fails = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        for rel, obj, rc, err in pool.map(compile_one, all_srcs):
            if rc == 0:
                objs.append(obj)
            else:
                fails.append((rel, err))
                print(f"FAIL {rel}:\n{err[:600]}", flush=True)

    print(f"FFmpeg compile: {len(objs)}/{len(all_srcs)} OK, {len(fails)} fail", flush=True)
    if fails:
        return 1

    # Minimal glue for libavcodec/hwcontext symbols (decoding is handled by OpenH264/libvpx/dav1d/Opus/FAAD2)
    glue_c = CFG / "ffmpeg_xbox_glue.c"
    glue_c.write_text("""\
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
long long llrint(double x) { return (long long)(x >= 0.0 ? (x + 0.5) : (x - 0.5)); }
int isinf(double x) { union { double d; uint64_t u; } v = { x }; return ((v.u & 0x7FFFFFFFFFFFFFFFULL) == 0x7FF0000000000000ULL); }
const uint16_t ff_ac3_channel_layout_tab[8] = { 0x04, 0x04, 0x03, 0x07, 0x103, 0x107, 0x33, 0x37 };
const uint16_t ff_mpa_freq_tab[3] = { 44100, 48000, 32000 };
void* avcodec_find_decoder(int id) { (void)id; return NULL; }
void* avcodec_find_encoder(int id) { (void)id; return NULL; }
void* av_codec_iterate(void** opaque) { (void)opaque; return NULL; }
void* avcodec_alloc_context3(const void* c) { (void)c; return calloc(1, 2048); }
void avcodec_free_context(void** ctx) { if (ctx && *ctx) { free(*ctx); *ctx = NULL; } }
int avcodec_open2(void* a, const void* b, void** c) { (void)a;(void)b;(void)c; return -1; }
int avcodec_is_open(void* a) { (void)a; return 0; }
void avcodec_string(char* buf, int sz, void* enc, int encode) { (void)enc;(void)encode; if (buf && sz > 0) buf[0] = 0; }
int avcodec_send_packet(void* a, const void* b) { (void)a;(void)b; return -1; }
int avcodec_receive_frame(void* a, void* b) { (void)a;(void)b; return -1; }
int avcodec_decode_subtitle2(void* a, void* b, int* c, void* d) { (void)a;(void)b;(void)d; if (c) *c = 0; return -1; }
void avsubtitle_free(void* s) { (void)s; }
void* av_parser_init(int id) { (void)id; return NULL; }
int av_parser_parse2(void* s, void* a, uint8_t** p, int* ps, const uint8_t* b, int bs, int64_t pts, int64_t dts, int64_t pos) { (void)s;(void)a;(void)b;(void)bs;(void)pts;(void)dts;(void)pos; if(p)*p=NULL; if(ps)*ps=0; return 0; }
void av_parser_close(void* s) { (void)s; }
const void* av_bsf_get_by_name(const char* n) { (void)n; return NULL; }
int av_bsf_alloc(const void* f, void** ctx) { (void)f; if(ctx)*ctx=NULL; return -1; }
int av_bsf_init(void* ctx) { (void)ctx; return -1; }
void av_bsf_free(void** ctx) { if(ctx)*ctx=NULL; }
int av_bsf_send_packet(void* c, void* p) { (void)c;(void)p; return -1; }
int av_bsf_receive_packet(void* c, void* p) { (void)c;(void)p; return -1; }
void* ff_refstruct_ref(void* p) { return p; }
void ff_refstruct_replace(void* dstp, void* src) { if (dstp) *(void**)dstp = src; }
int ff_get_buffer(void* a, void* b, int c) { (void)a;(void)b;(void)c; return -1; }
int av_hwframe_transfer_data(void* a, const void* b, int c) { (void)a;(void)b;(void)c; return -1; }
int av_hwframe_get_buffer(void* a, void* b, int c) { (void)a;(void)b;(void)c; return -1; }
int ff_vorbis_comment(void* s, void** m, const uint8_t* b, int sz, int only_chapters) { (void)s;(void)m;(void)b;(void)sz;(void)only_chapters; return 0; }
char* av_ts_make_time_string2(char* buf, int64_t ts, int num, int den) { (void)ts;(void)num;(void)den; if (buf) buf[0]=0; return buf; }
unsigned int ff_toupper4(unsigned int x) {
    unsigned int r = 0;
    for (int i = 0; i < 4; ++i) { unsigned c = (x >> (i * 8)) & 0xFFu; if (c >= 'a' && c <= 'z') c -= 32; r |= (c << (i * 8)); }
    return r;
}
#include <stdarg.h>
#include <stdio.h>
int av_sscanf(const char* str, const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    void* a0 = va_arg(ap, void*); void* a1 = va_arg(ap, void*);
    void* a2 = va_arg(ap, void*); void* a3 = va_arg(ap, void*);
    void* a4 = va_arg(ap, void*); void* a5 = va_arg(ap, void*);
    void* a6 = va_arg(ap, void*); void* a7 = va_arg(ap, void*);
    va_end(ap);
    return sscanf(str, fmt, a0, a1, a2, a3, a4, a5, a6, a7);
}
""", encoding="utf-8")
    glue_obj = OBJ / "ffmpeg_xbox_glue_c.obj"
    rg = subprocess.run([*cflags, "-c", str(glue_c), "-o", str(glue_obj)], cwd=ROOT, capture_output=True, text=True, errors="replace")
    if rg.returncode != 0:
        print("FAIL glue:", rg.stderr)
        return 1
    objs.append(glue_obj)

    lib = OUT / "libffmpeg_demux.lib"
    rsp = OUT / "libffmpeg_demux.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *objs]), encoding="utf-8")
    r = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], cwd=ROOT, capture_output=True, text=True)
    if r.returncode != 0:
        print("lib.exe failed:", r.stdout, r.stderr)
        return r.returncode
    print(f"BUILT libffmpeg_demux.lib ({len(objs)} objs, {lib.stat().st_size} bytes)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
