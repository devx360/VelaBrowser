#include "xbox_media_decoders.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "dr_mp3.h"

#define PL_MPEG_IMPLEMENTATION
#include "pl_mpeg.h"

static uint16_t read_le16(const uint8_t* p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_le32(const uint8_t* p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int xc_media_decode_wav(const uint8_t* data, unsigned size, XcDecodedAudio* out)
{
    if (!data || size < 44 || !out)
        return 0;
    memset(out, 0, sizeof(*out));
    if (memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0)
        return 0;

    unsigned pos = 12;
    unsigned channels = 0, sample_rate = 0, bits = 0, fmt_tag = 0;
    const uint8_t* pcm_data = NULL;
    unsigned pcm_bytes = 0;

    while (pos <= size - 8u) {
        uint32_t chunk_sz = read_le32(data + pos + 4);
        if (chunk_sz > size - pos - 8u)
            break;
        if (memcmp(data + pos, "fmt ", 4) == 0 && chunk_sz >= 16) {
            fmt_tag = read_le16(data + pos + 8);
            channels = read_le16(data + pos + 10);
            sample_rate = read_le32(data + pos + 12);
            bits = read_le16(data + pos + 22);
        } else if (memcmp(data + pos, "data", 4) == 0) {
            pcm_data = data + pos + 8;
            pcm_bytes = chunk_sz;
        }
        uint32_t pad_sz = chunk_sz + (chunk_sz & 1u);
        if (pad_sz < chunk_sz || pad_sz > size - pos - 8u)
            break;
        pos += 8u + pad_sz;
    }

    if (fmt_tag != 1 || !pcm_data || pcm_bytes == 0 ||
        (channels != 1 && channels != 2) || (bits != 8 && bits != 16) ||
        sample_rate < 8000u || sample_rate > 192000u)
        return 0;

    unsigned bytes_per_frame = channels * (bits / 8u);
    unsigned frames = pcm_bytes / bytes_per_frame;
    if (frames == 0 || frames > (64u * 1024u * 1024u) / (channels * (unsigned)sizeof(int16_t)))
        return 0;

    int16_t* dst = (int16_t*)malloc((size_t)frames * (size_t)channels * sizeof(int16_t));
    if (!dst)
        return 0;

    unsigned total_samples = frames * channels;
    if (bits == 16) {
        for (unsigned i = 0; i < total_samples; ++i)
            dst[i] = (int16_t)read_le16(pcm_data + i * 2u);
    } else {
        for (unsigned i = 0; i < total_samples; ++i)
            dst[i] = (int16_t)(((int)pcm_data[i] - 128) << 8);
    }

    out->pcm = dst;
    out->num_frames = frames;
    out->sample_rate = sample_rate;
    out->channels = channels;
    return 1;
}

int xc_media_decode_mp3(const uint8_t* data, unsigned size, XcDecodedAudio* out)
{
    if (!data || size < 16 || !out)
        return 0;
    memset(out, 0, sizeof(*out));
    drmp3_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    drmp3_uint64 frames = 0;
    drmp3_int16* pcm = drmp3_open_memory_and_read_pcm_frames_s16(data, (size_t)size, &cfg, &frames, NULL);
    if (!pcm || frames == 0) {
        if (pcm) drmp3_free(pcm, NULL);
        return 0;
    }
    out->pcm = pcm;
    out->num_frames = (unsigned)frames;
    out->sample_rate = cfg.sampleRate;
    out->channels = cfg.channels;
    return 1;
}

int xc_media_synth_sine_pcm16(float freq_hz, unsigned duration_ms, unsigned sample_rate, float gain, XcDecodedAudio* out)
{
    if (!out || sample_rate < 8000 || duration_ms == 0)
        return 0;
    memset(out, 0, sizeof(*out));
    if (gain < 0.0f) gain = 0.0f;
    if (gain > 1.0f) gain = 1.0f;
    unsigned frames = (unsigned)(((uint64_t)sample_rate * (uint64_t)duration_ms) / 1000u);
    if (frames == 0) frames = 1;
    int16_t* dst = (int16_t*)malloc((size_t)frames * 2u * sizeof(int16_t));
    if (!dst)
        return 0;
    const double two_pi_f = 6.28318530717958647692 * (double)freq_hz / (double)sample_rate;
    const double amp = 32767.0 * (double)gain;
    for (unsigned i = 0; i < frames; ++i) {
        int16_t s = (int16_t)(sin(two_pi_f * (double)i) * amp);
        dst[i * 2u] = s;
        dst[i * 2u + 1u] = s;
    }
    out->pcm = dst;
    out->num_frames = frames;
    out->sample_rate = sample_rate;
    out->channels = 2;
    return 1;
}

void xc_media_free_audio(XcDecodedAudio* audio)
{
    if (!audio) return;
    if (audio->pcm) free(audio->pcm);
    memset(audio, 0, sizeof(*audio));
}

static inline uint8_t clamp_u8(int v)
{
    if (v < 0) return 0;
    if (v > 255) return 255;
    return (uint8_t)v;
}

void xc_media_yuv420_to_argb32(
    const uint8_t* y_plane, unsigned y_stride,
    const uint8_t* u_plane, unsigned u_stride,
    const uint8_t* v_plane, unsigned v_stride,
    unsigned width, unsigned height,
    uint32_t* out_argb32)
{
    if (!y_plane || !u_plane || !v_plane || !out_argb32)
        return;
    for (unsigned y = 0; y < height; ++y) {
        const uint8_t* y_row = y_plane + y * y_stride;
        const uint8_t* u_row = u_plane + (y >> 1) * u_stride;
        const uint8_t* v_row = v_plane + (y >> 1) * v_stride;
        uint32_t* dst = out_argb32 + y * width;
        for (unsigned x = 0; x < width; ++x) {
            int Y = (int)y_row[x] - 16;
            int U = (int)u_row[x >> 1] - 128;
            int V = (int)v_row[x >> 1] - 128;
            int C = 298 * Y;
            uint8_t R = clamp_u8((C + 409 * V + 128) >> 8);
            uint8_t G = clamp_u8((C - 100 * U - 208 * V + 128) >> 8);
            uint8_t B = clamp_u8((C + 516 * U + 128) >> 8);
            dst[x] = 0xFF000000u | ((uint32_t)R << 16) | ((uint32_t)G << 8) | (uint32_t)B;
        }
    }
}

int xc_media_decode_mpeg1_first_frame(const uint8_t* data, unsigned size, XcDecodedVideoFrame* out)
{
    if (!data || size < 16 || !out)
        return 0;
    memset(out, 0, sizeof(*out));
    plm_t* plm = plm_create_with_memory((uint8_t*)data, (size_t)size, 0);
    if (!plm)
        return 0;
    plm_set_audio_enabled(plm, 0);
    plm_frame_t* frame = plm_decode_video(plm);
    if (!frame || frame->width == 0 || frame->height == 0) {
        plm_destroy(plm);
        return 0;
    }
    uint32_t* pixels = (uint32_t*)malloc((size_t)frame->width * (size_t)frame->height * sizeof(uint32_t));
    if (!pixels) {
        plm_destroy(plm);
        return 0;
    }
    xc_media_yuv420_to_argb32(
        frame->y.data, frame->y.width,
        frame->cb.data, frame->cb.width,
        frame->cr.data, frame->cr.width,
        frame->width, frame->height,
        pixels);
    out->argb32 = pixels;
    out->width = frame->width;
    out->height = frame->height;
    out->framerate = plm_get_framerate(plm);
    plm_destroy(plm);
    return 1;
}

void xc_media_free_video_frame(XcDecodedVideoFrame* frame)
{
    if (!frame) return;
    if (frame->argb32) free(frame->argb32);
    memset(frame, 0, sizeof(*frame));
}
