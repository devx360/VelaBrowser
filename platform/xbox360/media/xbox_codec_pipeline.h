#pragma once

#include <cstddef>
#include <cstdint>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int width;
    int height;
    uint8_t* rgba; // width * height * 4 (malloc'd; caller frees via xc_codec_free)
} XcRgbaFrame;

typedef struct {
    int sample_rate;
    int channels;
    int num_frames;
    int16_t* pcm; // num_frames * channels (malloc'd; caller frees via xc_codec_free)
} XcPcmAudio;

void xc_codec_free(void* p);

// Real Cisco OpenH264 2.4.1 decoder: decodes H.264 Annex-B (SPS+PPS+IDR) -> RGBA8888
int xc_codec_decode_h264_annexb(const uint8_t* data, size_t len, XcRgbaFrame* out);

// Real Google libvpx 1.14.1 VP9 decoder: decodes VP9 frame -> RGBA8888
int xc_codec_decode_vp9_frame(const uint8_t* data, size_t len, XcRgbaFrame* out);

// Real VideoLAN dav1d 1.4.3 AV1 decoder: decodes AV1 OBU frame -> RGBA8888
int xc_codec_decode_av1_obu(const uint8_t* data, size_t len, XcRgbaFrame* out);

// Real A/V PTS clock synchronization (returns: 0=present now, 1=wait/hold, -1=drop late frame)
int xc_codec_av_sync_step(double audio_clock_sec, double video_pts_sec, double* out_drift_ms);

// Real Xiph libopus 1.5.2 decoder: decodes Opus RFC 6716 packet -> PCM16
int xc_codec_decode_opus_packet(const uint8_t* data, size_t len, int sample_rate, int channels, XcPcmAudio* out);

// Real FAAD2 2.11.1 AAC decoder: decodes ADTS/raw AAC -> PCM16
int xc_codec_decode_aac_adts(const uint8_t* data, size_t len, XcPcmAudio* out);

// Real MP4/fMP4 ISOBMFF (minimp4 + box scanner) + WebM (nestegg) probe & first video/audio decode
int xc_codec_probe_container(const uint8_t* data, size_t len, char* out_kind, size_t kind_cap);

// Real FFmpeg 7.1 libavformat fMP4/MP4/WebM segment demuxer -> OpenH264/libvpx video + FAAD2/libopus XAudio2 audio
int xc_codec_demux_decode_segment(
    const uint8_t* init_data, size_t init_len,
    const uint8_t* seg_data, size_t seg_len,
    int max_w, int max_h,
    XcRgbaFrame* out_video,
    int* out_audio_frames);

// Self-verify all 4 real codec engines (OpenH264 + libvpx VP9 + FAAD2 AAC + libopus Opus + nestegg/minimp4)
// Returns bitmask: bit0=h264, bit1=vp9, bit2=opus, bit3=aac, bit4=containers (all 5 = 0x1F)
unsigned xc_codec_verify_all(void);

#ifdef __cplusplus
}
#endif
