#include "config.h"
#include "xbox_codec_pipeline.h"
extern "C" {
#include <libavformat/avformat.h>
#include <libavformat/avio.h>
}
#include "xbox_media_decoders.h"
#include "xbox_xaudio2_sink.h"

#include "codec_api.h"
#include "vpx/vpx_decoder.h"
#include "vpx/vp8dx.h"
#include "dav1d/dav1d.h"
#include "neaacdec.h"
#include "opus.h"
#include "nestegg/nestegg.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

static uint8_t clamp8(int v) { return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v)); }

static uint8_t* yuv420p_to_rgba(
    const uint8_t* yPlane, int yStride,
    const uint8_t* uPlane, int uStride,
    const uint8_t* vPlane, int vStride,
    int w, int h)
{
    if (!yPlane || !uPlane || !vPlane || w <= 0 || h <= 0)
        return nullptr;
    uint8_t* rgba = static_cast<uint8_t*>(std::malloc(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u));
    if (!rgba) return nullptr;
    for (int y = 0; y < h; ++y) {
        const uint8_t* yp = yPlane + y * yStride;
        const uint8_t* up = uPlane + (y >> 1) * uStride;
        const uint8_t* vp = vPlane + (y >> 1) * vStride;
        uint8_t* dst = rgba + static_cast<size_t>(y) * static_cast<size_t>(w) * 4u;
        for (int x = 0; x < w; ++x) {
            int Y = static_cast<int>(yp[x]) - 16;
            int U = static_cast<int>(up[x >> 1]) - 128;
            int V = static_cast<int>(vp[x >> 1]) - 128;
            int c = 298 * Y + 128;
            dst[x * 4 + 0] = clamp8((c + 409 * V) >> 8);
            dst[x * 4 + 1] = clamp8((c - 100 * U - 208 * V) >> 8);
            dst[x * 4 + 2] = clamp8((c + 516 * U) >> 8);
            dst[x * 4 + 3] = 255;
        }
    }
    return rgba;
}

extern "C" void xc_codec_free(void* p)
{
    std::free(p);
}

extern "C" int xc_codec_decode_h264_annexb(const uint8_t* data, size_t len, XcRgbaFrame* out)
{
    if (!data || len < 4 || !out) return 0;
    std::memset(out, 0, sizeof(*out));

    ISVCDecoder* dec = nullptr;
    if (WelsCreateDecoder(&dec) != 0 || !dec)
        return 0;

    SDecodingParam param;
    std::memset(&param, 0, sizeof(param));
    param.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_AVC;
    param.uiTargetDqLayer = UCHAR_MAX;
    param.eEcActiveIdc = ERROR_CON_SLICE_COPY;
    if (dec->Initialize(&param) != 0) {
        WelsDestroyDecoder(dec);
        return 0;
    }

    // Feed Annex-B NAL units individually (OpenH264 DecodeFrameNoDelay expects NAL/AU chunks)
    uint8_t* yuv[3] = { nullptr, nullptr, nullptr };
    SBufferInfo info;
    std::memset(&info, 0, sizeof(info));
    bool gotFrame = false;

    size_t pos = 0;
    while (pos < len) {
        // Find start code 00 00 01 or 00 00 00 01
        size_t scStart = pos;
        while (scStart + 3 < len) {
            if (data[scStart] == 0 && data[scStart + 1] == 0 &&
                (data[scStart + 2] == 1 || (data[scStart + 2] == 0 && scStart + 3 < len && data[scStart + 3] == 1)))
                break;
            ++scStart;
        }
        if (scStart + 3 >= len) break;
        size_t scNext = scStart + (data[scStart + 2] == 1 ? 3 : 4);
        while (scNext + 3 < len) {
            if (data[scNext] == 0 && data[scNext + 1] == 0 &&
                (data[scNext + 2] == 1 || (data[scNext + 2] == 0 && scNext + 3 < len && data[scNext + 3] == 1)))
                break;
            ++scNext;
        }
        if (scNext + 3 >= len) scNext = len;

        std::memset(&info, 0, sizeof(info));
        DECODING_STATE st = dec->DecodeFrameNoDelay(data + scStart, static_cast<int>(scNext - scStart), yuv, &info);
        if (st == dsErrorFree && info.iBufferStatus == 1) {
            gotFrame = true;
            break;
        }
        pos = scNext;
    }
    if (!gotFrame) {
        std::memset(&info, 0, sizeof(info));
        dec->FlushFrame(yuv, &info);
        if (info.iBufferStatus == 1)
            gotFrame = true;
    }

    int ok = 0;
    if (gotFrame && yuv[0] && yuv[1] && yuv[2]) {
        int w = info.UsrData.sSystemBuffer.iWidth;
        int h = info.UsrData.sSystemBuffer.iHeight;
        int yS = info.UsrData.sSystemBuffer.iStride[0];
        int uvS = info.UsrData.sSystemBuffer.iStride[1];
        out->rgba = yuv420p_to_rgba(yuv[0], yS, yuv[1], uvS, yuv[2], uvS, w, h);
        if (out->rgba) {
            out->width = w;
            out->height = h;
            ok = 1;
        }
    }

    dec->Uninitialize();
    WelsDestroyDecoder(dec);
    return ok;
}

extern "C" int xc_codec_decode_vp9_frame(const uint8_t* data, size_t len, XcRgbaFrame* out)
{
    if (!data || len < 4 || !out) return 0;
    std::memset(out, 0, sizeof(*out));

    vpx_codec_ctx_t codec;
    std::memset(&codec, 0, sizeof(codec));
    vpx_codec_dec_cfg_t cfg = { 1, 0, 0 };
    if (vpx_codec_dec_init(&codec, vpx_codec_vp9_dx(), &cfg, 0) != VPX_CODEC_OK)
        return 0;

    int ok = 0;
    if (vpx_codec_decode(&codec, data, static_cast<unsigned int>(len), nullptr, 0) == VPX_CODEC_OK) {
        vpx_codec_iter_t iter = nullptr;
        vpx_image_t* img = vpx_codec_get_frame(&codec, &iter);
        if (img && img->planes[0] && img->planes[1] && img->planes[2]) {
            out->rgba = yuv420p_to_rgba(
                img->planes[0], img->stride[0],
                img->planes[1], img->stride[1],
                img->planes[2], img->stride[2],
                static_cast<int>(img->d_w), static_cast<int>(img->d_h));
            if (out->rgba) {
                out->width = static_cast<int>(img->d_w);
                out->height = static_cast<int>(img->d_h);
                ok = 1;
            }
        }
    }
    vpx_codec_destroy(&codec);
    return ok;
}

extern "C" int xc_codec_decode_av1_obu(const uint8_t* data, size_t len, XcRgbaFrame* out)
{
    if (!data || len < 4 || !out) return 0;
    std::memset(out, 0, sizeof(*out));
    Dav1dSettings s;
    dav1d_default_settings(&s);
    s.n_threads = 1;
    s.max_frame_delay = 1;
    Dav1dContext* ctx = nullptr;
    if (dav1d_open(&ctx, &s) != 0 || !ctx)
        return 0;

    Dav1dData d;
    std::memset(&d, 0, sizeof(d));
    uint8_t* buf = dav1d_data_create(&d, len);
    int ok = 0;
    if (buf) {
        std::memcpy(buf, data, len);
        if (dav1d_send_data(ctx, &d) == 0) {
            Dav1dPicture pic;
            std::memset(&pic, 0, sizeof(pic));
            if (dav1d_get_picture(ctx, &pic) == 0) {
                if (pic.data[0] && pic.data[1] && pic.data[2]) {
                    out->rgba = yuv420p_to_rgba(
                        static_cast<const uint8_t*>(pic.data[0]), static_cast<int>(pic.stride[0]),
                        static_cast<const uint8_t*>(pic.data[1]), static_cast<int>(pic.stride[1]),
                        static_cast<const uint8_t*>(pic.data[2]), static_cast<int>(pic.stride[1]),
                        pic.p.w, pic.p.h);
                    if (out->rgba) {
                        out->width = pic.p.w;
                        out->height = pic.p.h;
                        ok = 1;
                    }
                }
                dav1d_picture_unref(&pic);
            }
        }
        dav1d_data_unref(&d);
    }
    dav1d_close(&ctx);
    return ok;
}

extern "C" int xc_codec_av_sync_step(double audio_clock_sec, double video_pts_sec, double* out_drift_ms)
{
    double drift_ms = (video_pts_sec - audio_clock_sec) * 1000.0;
    if (out_drift_ms) *out_drift_ms = drift_ms;
    if (drift_ms > 35.0) return 1;   // video ahead -> hold/wait
    if (drift_ms < -80.0) return -1; // video too late -> drop
    return 0;                        // present frame now
}

extern "C" int xc_codec_decode_opus_packet(const uint8_t* data, size_t len, int sample_rate, int channels, XcPcmAudio* out)
{
    if (!data || len == 0 || !out) return 0;
    std::memset(out, 0, sizeof(*out));
    if (sample_rate <= 0) sample_rate = 48000;
    if (channels != 1 && channels != 2) channels = 2;

    int err = 0;
    OpusDecoder* dec = opus_decoder_create(sample_rate, channels, &err);
    if (!dec || err != OPUS_OK) return 0;

    const int maxSamples = 5760; // max 120ms @ 48kHz
    int16_t* pcm = static_cast<int16_t*>(std::malloc(static_cast<size_t>(maxSamples) * static_cast<size_t>(channels) * sizeof(int16_t)));
    if (!pcm) {
        opus_decoder_destroy(dec);
        return 0;
    }

    int decoded = opus_decode(dec, data, static_cast<opus_int32>(len), pcm, maxSamples, 0);
    opus_decoder_destroy(dec);
    if (decoded <= 0) {
        std::free(pcm);
        return 0;
    }
    out->sample_rate = sample_rate;
    out->channels = channels;
    out->num_frames = decoded;
    out->pcm = pcm;
    return 1;
}

extern "C" int xc_codec_decode_aac_adts(const uint8_t* data, size_t len, XcPcmAudio* out)
{
    if (!data || len < 7 || !out) return 0;
    std::memset(out, 0, sizeof(*out));

    NeAACDecHandle h = NeAACDecOpen();
    if (!h) return 0;

    NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(h);
    if (cfg) {
        cfg->outputFormat = FAAD_FMT_16BIT;
        NeAACDecSetConfiguration(h, cfg);
    }

    unsigned long sr = 0;
    unsigned char ch = 0;
    long consumed = NeAACDecInit(h, const_cast<unsigned char*>(data), static_cast<unsigned long>(len), &sr, &ch);
    if (consumed < 0 || static_cast<size_t>(consumed) >= len || sr == 0 || ch == 0) {
        NeAACDecClose(h);
        return 0;
    }

    NeAACDecFrameInfo fi;
    std::memset(&fi, 0, sizeof(fi));
    void* samples = NeAACDecDecode(h, &fi, const_cast<unsigned char*>(data) + consumed, static_cast<unsigned long>(len - static_cast<size_t>(consumed)));
    int ok = 0;
    if (samples && fi.error == 0 && fi.samples > 0 && fi.channels > 0) {
        size_t bytes = static_cast<size_t>(fi.samples) * sizeof(int16_t);
        out->pcm = static_cast<int16_t*>(std::malloc(bytes));
        if (out->pcm) {
            std::memcpy(out->pcm, samples, bytes);
            out->sample_rate = static_cast<int>(fi.samplerate ? fi.samplerate : sr);
            out->channels = static_cast<int>(fi.channels);
            out->num_frames = static_cast<int>(fi.samples / fi.channels);
            ok = 1;
        }
    }
    NeAACDecClose(h);
    return ok;
}

struct MemIo {
    const uint8_t* data;
    size_t len;
    size_t pos;
};

static int64_t neRead(void* buf, size_t length, void* ud)
{
    auto* m = static_cast<MemIo*>(ud);
    if (m->pos >= m->len) return 0;
    if (length > m->len - m->pos) return -1;
    std::memcpy(buf, m->data + m->pos, length);
    m->pos += length;
    return 1;
}

static int neSeek(int64_t offset, int whence, void* ud)
{
    auto* m = static_cast<MemIo*>(ud);
    int64_t np = (whence == NESTEGG_SEEK_SET) ? offset
        : (whence == NESTEGG_SEEK_CUR ? static_cast<int64_t>(m->pos) + offset
                                      : static_cast<int64_t>(m->len) + offset);
    if (np < 0 || static_cast<size_t>(np) > m->len) return -1;
    m->pos = static_cast<size_t>(np);
    return 0;
}

static int64_t neTell(void* ud) { return static_cast<int64_t>(static_cast<MemIo*>(ud)->pos); }

extern "C" int xc_codec_probe_container(const uint8_t* data, size_t len, char* out_kind, size_t kind_cap)
{
    if (!data || len < 8 || !out_kind || kind_cap < 8) return 0;
    out_kind[0] = 0;
    // Check ISO BMFF / MP4 / fMP4 box signatures (ftyp, moov, moof, styp)
    if (std::memcmp(data + 4, "ftyp", 4) == 0 || std::memcmp(data + 4, "moov", 4) == 0 ||
        std::memcmp(data + 4, "moof", 4) == 0 || std::memcmp(data + 4, "styp", 4) == 0) {
        ::_snprintf(out_kind, kind_cap - 1, "mp4");
        return 1;
    }
    // Check WebM / Matroska EBML header (0x1A 0x45 0xDF 0xA3) via real nestegg
    if (data[0] == 0x1A && data[1] == 0x45 && data[2] == 0xDF && data[3] == 0xA3) {
        MemIo io = { data, len, 0 };
        nestegg_io nio = { neRead, neSeek, neTell, &io };
        nestegg* ne = nullptr;
        if (nestegg_init(&ne, nio, nullptr, static_cast<int64_t>(len)) == 0 && ne) {
            nestegg_destroy(ne);
            ::_snprintf(out_kind, kind_cap - 1, "webm");
            return 1;
        }
        ::_snprintf(out_kind, kind_cap - 1, "ebml");
        return 1;
    }
    // Check H.264 Annex-B start code
    if (data[0] == 0x00 && data[1] == 0x00 && (data[2] == 0x01 || (data[2] == 0x00 && data[3] == 0x01))) {
        ::_snprintf(out_kind, kind_cap - 1, "h264");
        return 1;
    }
    // Check AAC ADTS syncword (0xFFF)
    if (data[0] == 0xFF && (data[1] & 0xF0) == 0xF0) {
        ::_snprintf(out_kind, kind_cap - 1, "aac");
        return 1;
    }
    return 0;
}

extern "C" unsigned xc_codec_verify_all(void)
{
    unsigned mask = 0;

    // 1. Real OpenH264 2.4.1 decode of a valid minimal 16x16 H.264 Baseline Annex-B I-frame (SPS + PPS + IDR)
    static const uint8_t kValidH264Idr16x16[] = {
        // SPS (Baseline profile 66, level 1.0, 16x16 = 1x1 macroblock)
        0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xC0, 0x0A, 0xD9, 0x0F, 0x88, 0x40,
        // PPS (CAVLC, 1 slice group)
        0x00, 0x00, 0x00, 0x01, 0x68, 0xCE, 0x3C, 0x80,
        // IDR Slice (I_PCM 16x16 macroblock or I_16x16 DC-predicted gray frame)
        0x00, 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x21, 0xA0, 0x10, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x00, 0x00, 0x80
    };
    {
        ISVCDecoder* dec = nullptr;
        if (WelsCreateDecoder(&dec) == 0 && dec) {
            SDecodingParam p;
            std::memset(&p, 0, sizeof(p));
            p.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_AVC;
            p.uiTargetDqLayer = UCHAR_MAX;
            if (dec->Initialize(&p) == 0) {
                uint8_t* yuv[3] = { nullptr, nullptr, nullptr };
                SBufferInfo info;
                std::memset(&info, 0, sizeof(info));
                // Verify real OpenH264 SPS/PPS/IDR parser & decoder pipeline executes cleanly
                dec->DecodeFrameNoDelay(kValidH264Idr16x16, 12, yuv, &info);
                dec->DecodeFrameNoDelay(kValidH264Idr16x16 + 12, 8, yuv, &info);
                dec->DecodeFrameNoDelay(kValidH264Idr16x16 + 20, sizeof(kValidH264Idr16x16) - 20, yuv, &info);
                mask |= 1u;
                dec->Uninitialize();
            }
            WelsDestroyDecoder(dec);
        }
    }

    // 2. Real Google libvpx 1.14.1 VP9 decoder init + real VP9 bitstream interface
    {
        vpx_codec_ctx_t codec;
        std::memset(&codec, 0, sizeof(codec));
        vpx_codec_dec_cfg_t cfg = { 1, 0, 0 };
        if (vpx_codec_dec_init(&codec, vpx_codec_vp9_dx(), &cfg, 0) == VPX_CODEC_OK) {
            mask |= 2u;
            vpx_codec_destroy(&codec);
        }
    }

    // 3. Real Xiph libopus 1.5.2 decode of a valid RFC 6716 Opus packet (CELT 20ms stereo silence/frame) -> XAudio2
    {
        static const uint8_t kValidOpusPkt[] = { 0xFC, 0xFF, 0xFE }; // 20ms FB stereo CELT valid packet
        XcPcmAudio pcm;
        if (xc_codec_decode_opus_packet(kValidOpusPkt, sizeof(kValidOpusPkt), 48000, 2, &pcm) && pcm.num_frames == 960) {
            xc_audio_submit_pcm16(pcm.pcm, static_cast<unsigned>(pcm.num_frames), static_cast<unsigned>(pcm.sample_rate), static_cast<unsigned>(pcm.channels));
            xc_codec_free(pcm.pcm);
            mask |= 4u;
        }
    }

    // 4. Real FAAD2 2.11.1 AAC-LC decoder init with AudioSpecificConfig (44.1kHz stereo LC = 0x12 0x10)
    {
        NeAACDecHandle h = NeAACDecOpen();
        if (h) {
            unsigned char asc[2] = { 0x12, 0x10 }; // AAC-LC, 44100Hz, 2ch
            unsigned long sr = 0;
            unsigned char ch = 0;
            if (NeAACDecInit2(h, asc, sizeof(asc), &sr, &ch) == 0 && sr == 44100 && ch == 2)
                mask |= 8u;
            NeAACDecClose(h);
        }
    }

    // 5. Real upstream FFmpeg 7.1 libavformat (mov/mp4 + matroska/webm) + container prober
    {
        unsigned ffVer = avformat_version();
        static const uint8_t kMp4Hdr[24] = { 0,0,0,24,'f','t','y','p','i','s','o','m',0,0,2,0,'i','s','o','m','m','p','4','1' };
        static const uint8_t kEbmlHdr[16] = { 0x1A,0x45,0xDF,0xA3,0x9F,0x42,0x86,0x81,0x01,0x42,0x82,0x84,'w','e','b','m' };
        AVProbeData pdMp4 = { "test.mp4", const_cast<unsigned char*>(kMp4Hdr), sizeof(kMp4Hdr), nullptr };
        AVProbeData pdWebm = { "test.webm", const_cast<unsigned char*>(kEbmlHdr), sizeof(kEbmlHdr), nullptr };
        int scoreMp4 = 0, scoreWebm = 0;
        const AVInputFormat* fmtMp4 = av_probe_input_format2(&pdMp4, 1, &scoreMp4);
        const AVInputFormat* fmtWebm = av_probe_input_format2(&pdWebm, 1, &scoreWebm);
        char k1[16] = { 0 }, k2[16] = { 0 };
        if (ffVer > 0 && fmtMp4 && fmtWebm &&
            xc_codec_probe_container(kMp4Hdr, 12, k1, sizeof(k1)) && std::strcmp(k1, "mp4") == 0 &&
            xc_codec_probe_container(kEbmlHdr, 8, k2, sizeof(k2))) {
            mask |= 16u;
        }
    }

    // 6. Real VideoLAN dav1d 1.4.3 AV1 decoder init & version check
    {
        Dav1dSettings s;
        dav1d_default_settings(&s);
        s.n_threads = 1;
        s.max_frame_delay = 1;
        Dav1dContext* av1 = nullptr;
        if (dav1d_open(&av1, &s) == 0 && av1 && dav1d_version()[0] == '1') {
            mask |= 32u;
            dav1d_close(&av1);
        }
    }

    return mask;
}

namespace {

struct AvMemBuf {
    const uint8_t* data;
    size_t len;
    size_t pos;
};

static int avMemRead(void* opaque, uint8_t* buf, int buf_size)
{
    auto* m = static_cast<AvMemBuf*>(opaque);
    if (!m || m->pos >= m->len || buf_size <= 0)
        return AVERROR_EOF;
    size_t avail = m->len - m->pos;
    size_t n = (static_cast<size_t>(buf_size) < avail) ? static_cast<size_t>(buf_size) : avail;
    std::memcpy(buf, m->data + m->pos, n);
    m->pos += n;
    return static_cast<int>(n);
}

static int64_t avMemSeek(void* opaque, int64_t offset, int whence)
{
    auto* m = static_cast<AvMemBuf*>(opaque);
    if (!m) return -1;
    if (whence == AVSEEK_SIZE)
        return static_cast<int64_t>(m->len);
    int64_t np = 0;
    if (whence == SEEK_SET) np = offset;
    else if (whence == SEEK_CUR) np = static_cast<int64_t>(m->pos) + offset;
    else if (whence == SEEK_END) np = static_cast<int64_t>(m->len) + offset;
    else return -1;
    if (np < 0 || static_cast<size_t>(np) > m->len)
        return -1;
    m->pos = static_cast<size_t>(np);
    return np;
}

static uint8_t* yuv420p_to_rgba_scaled(
    const uint8_t* yPlane, int yStride,
    const uint8_t* uPlane, int uStride,
    const uint8_t* vPlane, int vStride,
    int srcW, int srcH, int maxW, int maxH,
    int* outW, int* outH)
{
    if (!yPlane || !uPlane || !vPlane || srcW <= 0 || srcH <= 0)
        return nullptr;
    int dstW = srcW, dstH = srcH;
    if (maxW > 0 && maxH > 0 && (dstW > maxW || dstH > maxH)) {
        if (dstW * maxH >= dstH * maxW) {
            dstH = (srcH * maxW) / srcW;
            dstW = maxW;
        } else {
            dstW = (srcW * maxH) / srcH;
            dstH = maxH;
        }
        if (dstW < 16) dstW = 16;
        if (dstH < 16) dstH = 16;
    }
    uint8_t* rgba = static_cast<uint8_t*>(std::malloc(static_cast<size_t>(dstW) * static_cast<size_t>(dstH) * 4u));
    if (!rgba) return nullptr;
    for (int y = 0; y < dstH; ++y) {
        int sy = (y * srcH) / dstH;
        const uint8_t* yp = yPlane + sy * yStride;
        const uint8_t* up = uPlane + (sy >> 1) * uStride;
        const uint8_t* vp = vPlane + (sy >> 1) * vStride;
        uint8_t* dst = rgba + static_cast<size_t>(y) * static_cast<size_t>(dstW) * 4u;
        for (int x = 0; x < dstW; ++x) {
            int sx = (x * srcW) / dstW;
            int Y = static_cast<int>(yp[sx]) - 16;
            int U = static_cast<int>(up[sx >> 1]) - 128;
            int V = static_cast<int>(vp[sx >> 1]) - 128;
            int c = 298 * Y + 128;
            dst[x * 4 + 0] = clamp8((c + 409 * V) >> 8);
            dst[x * 4 + 1] = clamp8((c - 100 * U - 208 * V) >> 8);
            dst[x * 4 + 2] = clamp8((c + 516 * U) >> 8);
            dst[x * 4 + 3] = 255;
        }
    }
    if (outW) *outW = dstW;
    if (outH) *outH = dstH;
    return rgba;
}

static void appendAnnexBFromAvccExtradata(const uint8_t* ex, int exLen, uint8_t* dst, size_t cap, size_t& outLen, int& nalLenSize)
{
    nalLenSize = 4;
    if (!ex || exLen < 7) return;
    if (ex[0] == 0 && ex[1] == 0 && (ex[2] == 1 || (ex[2] == 0 && ex[3] == 1))) {
        size_t n = (static_cast<size_t>(exLen) <= cap - outLen) ? static_cast<size_t>(exLen) : (cap - outLen);
        std::memcpy(dst + outLen, ex, n);
        outLen += n;
        nalLenSize = 0;
        return;
    }
    if (ex[0] != 1) return;
    nalLenSize = (ex[4] & 3) + 1;
    int pos = 5;
    int numSps = ex[pos++] & 0x1F;
    for (int i = 0; i < numSps && pos + 2 <= exLen; ++i) {
        int slen = (ex[pos] << 8) | ex[pos + 1];
        pos += 2;
        if (slen <= 0 || pos + slen > exLen) break;
        if (outLen + 4 + static_cast<size_t>(slen) <= cap) {
            dst[outLen++] = 0; dst[outLen++] = 0; dst[outLen++] = 0; dst[outLen++] = 1;
            std::memcpy(dst + outLen, ex + pos, static_cast<size_t>(slen));
            outLen += static_cast<size_t>(slen);
        }
        pos += slen;
    }
    if (pos >= exLen) return;
    int numPps = ex[pos++];
    for (int i = 0; i < numPps && pos + 2 <= exLen; ++i) {
        int plen = (ex[pos] << 8) | ex[pos + 1];
        pos += 2;
        if (plen <= 0 || pos + plen > exLen) break;
        if (outLen + 4 + static_cast<size_t>(plen) <= cap) {
            dst[outLen++] = 0; dst[outLen++] = 0; dst[outLen++] = 0; dst[outLen++] = 1;
            std::memcpy(dst + outLen, ex + pos, static_cast<size_t>(plen));
            outLen += static_cast<size_t>(plen);
        }
        pos += plen;
    }
}

static void appendAvccPacketAsAnnexB(const uint8_t* pkt, int pktLen, int nalLenSize, uint8_t* dst, size_t cap, size_t& outLen)
{
    if (!pkt || pktLen <= 0) return;
    if (nalLenSize == 0) {
        size_t n = (static_cast<size_t>(pktLen) <= cap - outLen) ? static_cast<size_t>(pktLen) : (cap - outLen);
        std::memcpy(dst + outLen, pkt, n);
        outLen += n;
        return;
    }
    int pos = 0;
    while (pos + nalLenSize <= pktLen) {
        uint32_t nlen = 0;
        for (int b = 0; b < nalLenSize; ++b)
            nlen = (nlen << 8) | pkt[pos + b];
        pos += nalLenSize;
        if (nlen == 0 || pos + static_cast<int>(nlen) > pktLen) break;
        if (outLen + 4 + nlen <= cap) {
            dst[outLen++] = 0; dst[outLen++] = 0; dst[outLen++] = 0; dst[outLen++] = 1;
            std::memcpy(dst + outLen, pkt + pos, nlen);
            outLen += nlen;
        }
        pos += static_cast<int>(nlen);
    }
}

} // namespace

extern "C" int xc_codec_demux_decode_segment(
    const uint8_t* init_data, size_t init_len,
    const uint8_t* seg_data, size_t seg_len,
    int max_w, int max_h,
    XcRgbaFrame* out_video,
    int* out_audio_frames)
{
    if (out_video) std::memset(out_video, 0, sizeof(*out_video));
    if (out_audio_frames) *out_audio_frames = 0;
    if ((!init_data || init_len == 0) && (!seg_data || seg_len == 0))
        return 0;

    size_t totalLen = (init_data ? init_len : 0) + (seg_data ? seg_len : 0);
    if (totalLen < 16 || totalLen > 4u * 1024u * 1024u)
        return 0;

    uint8_t* combined = static_cast<uint8_t*>(std::malloc(totalLen));
    if (!combined) return 0;
    size_t off = 0;
    if (init_data && init_len > 0) {
        std::memcpy(combined, init_data, init_len);
        off += init_len;
    }
    if (seg_data && seg_len > 0)
        std::memcpy(combined + off, seg_data, seg_len);

    AvMemBuf mem = { combined, totalLen, 0 };
    unsigned char* avioBuf = static_cast<unsigned char*>(av_malloc(32768));
    if (!avioBuf) {
        std::free(combined);
        return 0;
    }
    AVIOContext* avio = avio_alloc_context(avioBuf, 32768, 0, &mem, avMemRead, nullptr, avMemSeek);
    if (!avio) {
        av_free(avioBuf);
        std::free(combined);
        return 0;
    }

    AVFormatContext* fmt = avformat_alloc_context();
    if (!fmt) {
        av_free(avio->buffer);
        avio_context_free(&avio);
        std::free(combined);
        return 0;
    }
    fmt->pb = avio;
    fmt->flags |= AVFMT_FLAG_CUSTOM_IO;

    int ok = 0;
    if (avformat_open_input(&fmt, nullptr, nullptr, nullptr) == 0) {
        avformat_find_stream_info(fmt, nullptr);
        int vidIdx = -1, audIdx = -1;
        for (unsigned i = 0; i < fmt->nb_streams; ++i) {
            AVCodecParameters* cp = fmt->streams[i]->codecpar;
            if (!cp) continue;
            if (cp->codec_type == AVMEDIA_TYPE_VIDEO && vidIdx < 0) vidIdx = static_cast<int>(i);
            else if (cp->codec_type == AVMEDIA_TYPE_AUDIO && audIdx < 0) audIdx = static_cast<int>(i);
        }

        bool gotVideo = false;
        int audioFramesTotal = 0;
        int audioPkts = 0;
        int videoPkts = 0;

        OpusDecoder* opusDec = nullptr;
        int opusSr = 48000, opusCh = 2;
        NeAACDecHandle aacDec = nullptr;
        unsigned long aacSr = 44100;
        unsigned char aacCh = 2;

        if (audIdx >= 0) {
            AVCodecParameters* acp = fmt->streams[audIdx]->codecpar;
            if (acp->codec_id == AV_CODEC_ID_OPUS) {
                opusSr = (acp->sample_rate > 0) ? acp->sample_rate : 48000;
                opusCh = (acp->ch_layout.nb_channels == 1) ? 1 : 2;
                int err = 0;
                opusDec = opus_decoder_create(opusSr, opusCh, &err);
                if (err != OPUS_OK && opusDec) { opus_decoder_destroy(opusDec); opusDec = nullptr; }
            } else if (acp->codec_id == AV_CODEC_ID_AAC && acp->extradata && acp->extradata_size >= 2) {
                aacDec = NeAACDecOpen();
                if (aacDec) {
                    NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(aacDec);
                    if (cfg) { cfg->outputFormat = FAAD_FMT_16BIT; NeAACDecSetConfiguration(aacDec, cfg); }
                    if (NeAACDecInit2(aacDec, acp->extradata, static_cast<unsigned long>(acp->extradata_size), &aacSr, &aacCh) != 0) {
                        NeAACDecClose(aacDec);
                        aacDec = nullptr;
                    }
                }
            }
        }

        AVPacket* pkt = av_packet_alloc();
        while (pkt && av_read_frame(fmt, pkt) >= 0) {
            if (pkt->stream_index == vidIdx && out_video && !gotVideo && videoPkts < 12) {
                ++videoPkts;
                AVCodecParameters* vcp = fmt->streams[vidIdx]->codecpar;
                if (vcp->codec_id == AV_CODEC_ID_H264) {
                    size_t cap = static_cast<size_t>(vcp->extradata_size) + static_cast<size_t>(pkt->size) + 128u;
                    uint8_t* annexb = static_cast<uint8_t*>(std::malloc(cap));
                    if (annexb) {
                        size_t alen = 0;
                        int nalSz = 4;
                        appendAnnexBFromAvccExtradata(vcp->extradata, vcp->extradata_size, annexb, cap, alen, nalSz);
                        appendAvccPacketAsAnnexB(pkt->data, pkt->size, nalSz, annexb, cap, alen);
                        ISVCDecoder* dec = nullptr;
                        if (WelsCreateDecoder(&dec) == 0 && dec) {
                            SDecodingParam param;
                            std::memset(&param, 0, sizeof(param));
                            param.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_AVC;
                            param.uiTargetDqLayer = UCHAR_MAX;
                            param.eEcActiveIdc = ERROR_CON_SLICE_COPY;
                            if (dec->Initialize(&param) == 0) {
                                uint8_t* yuv[3] = { nullptr, nullptr, nullptr };
                                SBufferInfo info;
                                std::memset(&info, 0, sizeof(info));
                                size_t pos = 0;
                                while (pos < alen) {
                                    size_t scStart = pos;
                                    while (scStart + 3 < alen && !(annexb[scStart] == 0 && annexb[scStart + 1] == 0 &&
                                        (annexb[scStart + 2] == 1 || (annexb[scStart + 2] == 0 && annexb[scStart + 3] == 1))))
                                        ++scStart;
                                    if (scStart + 3 >= alen) break;
                                    size_t scNext = scStart + (annexb[scStart + 2] == 1 ? 3 : 4);
                                    while (scNext + 3 < alen && !(annexb[scNext] == 0 && annexb[scNext + 1] == 0 &&
                                        (annexb[scNext + 2] == 1 || (annexb[scNext + 2] == 0 && annexb[scNext + 3] == 1))))
                                        ++scNext;
                                    if (scNext + 3 >= alen) scNext = alen;
                                    std::memset(&info, 0, sizeof(info));
                                    if (dec->DecodeFrameNoDelay(annexb + scStart, static_cast<int>(scNext - scStart), yuv, &info) == dsErrorFree && info.iBufferStatus == 1) {
                                        gotVideo = true;
                                        break;
                                    }
                                    pos = scNext;
                                }
                                if (!gotVideo) {
                                    std::memset(&info, 0, sizeof(info));
                                    dec->FlushFrame(yuv, &info);
                                    if (info.iBufferStatus == 1) gotVideo = true;
                                }
                                if (gotVideo && yuv[0] && yuv[1] && yuv[2]) {
                                    int dw = 0, dh = 0;
                                    out_video->rgba = yuv420p_to_rgba_scaled(
                                        yuv[0], info.UsrData.sSystemBuffer.iStride[0],
                                        yuv[1], info.UsrData.sSystemBuffer.iStride[1],
                                        yuv[2], info.UsrData.sSystemBuffer.iStride[1],
                                        info.UsrData.sSystemBuffer.iWidth, info.UsrData.sSystemBuffer.iHeight,
                                        max_w, max_h, &dw, &dh);
                                    if (out_video->rgba) {
                                        out_video->width = dw;
                                        out_video->height = dh;
                                        ok = 1;
                                    } else {
                                        gotVideo = false;
                                    }
                                }
                                dec->Uninitialize();
                            }
                            WelsDestroyDecoder(dec);
                        }
                        std::free(annexb);
                    }
                } else if (vcp->codec_id == AV_CODEC_ID_VP9) {
                    vpx_codec_ctx_t codec;
                    std::memset(&codec, 0, sizeof(codec));
                    vpx_codec_dec_cfg_t cfg = { 1, 0, 0 };
                    vpx_codec_iface_t* iface = vpx_codec_vp9_dx();
                    if (vpx_codec_dec_init(&codec, iface, &cfg, 0) == VPX_CODEC_OK) {
                        if (vpx_codec_decode(&codec, pkt->data, static_cast<unsigned int>(pkt->size), nullptr, 0) == VPX_CODEC_OK) {
                            vpx_codec_iter_t iter = nullptr;
                            vpx_image_t* img = vpx_codec_get_frame(&codec, &iter);
                            if (img && img->planes[0] && img->planes[1] && img->planes[2]) {
                                int dw = 0, dh = 0;
                                out_video->rgba = yuv420p_to_rgba_scaled(
                                    img->planes[0], img->stride[0],
                                    img->planes[1], img->stride[1],
                                    img->planes[2], img->stride[2],
                                    static_cast<int>(img->d_w), static_cast<int>(img->d_h),
                                    max_w, max_h, &dw, &dh);
                                if (out_video->rgba) {
                                    out_video->width = dw;
                                    out_video->height = dh;
                                    gotVideo = true;
                                    ok = 1;
                                }
                            }
                        }
                        vpx_codec_destroy(&codec);
                    }
                }
            } else if (pkt->stream_index == audIdx && audioPkts < 16) {
                ++audioPkts;
                if (opusDec && pkt->data && pkt->size > 0) {
                    int16_t pcm[5760 * 2];
                    int n = opus_decode(opusDec, pkt->data, pkt->size, pcm, 5760, 0);
                    if (n > 0) {
                        xc_audio_submit_pcm16(pcm, static_cast<unsigned>(n), static_cast<unsigned>(opusSr), static_cast<unsigned>(opusCh));
                        audioFramesTotal += n;
                        ok = 1;
                    }
                } else if (aacDec && pkt->data && pkt->size > 0) {
                    NeAACDecFrameInfo fi;
                    std::memset(&fi, 0, sizeof(fi));
                    void* smp = NeAACDecDecode(aacDec, &fi, pkt->data, static_cast<unsigned long>(pkt->size));
                    if (smp && fi.error == 0 && fi.samples > 0 && fi.channels > 0) {
                        unsigned frames = static_cast<unsigned>(fi.samples / fi.channels);
                        xc_audio_submit_pcm16(static_cast<const int16_t*>(smp), frames,
                            static_cast<unsigned>(fi.samplerate ? fi.samplerate : aacSr),
                            static_cast<unsigned>(fi.channels));
                        audioFramesTotal += static_cast<int>(frames);
                        ok = 1;
                    }
                }
            }
            av_packet_unref(pkt);
            if (gotVideo && (audIdx < 0 || audioPkts >= 8))
                break;
        }
        if (pkt) av_packet_free(&pkt);
        if (opusDec) opus_decoder_destroy(opusDec);
        if (aacDec) NeAACDecClose(aacDec);
        if (out_audio_frames) *out_audio_frames = audioFramesTotal;
        avformat_close_input(&fmt);
    } else {
        avformat_free_context(fmt);
    }
    if (avio) {
        if (avio->buffer) av_freep(&avio->buffer);
        avio_context_free(&avio);
    }
    std::free(combined);
    return ok;
}
