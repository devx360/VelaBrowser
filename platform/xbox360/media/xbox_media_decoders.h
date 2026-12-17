#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int16_t* pcm;
    unsigned num_frames;
    unsigned sample_rate;
    unsigned channels;
} XcDecodedAudio;

typedef struct {
    uint32_t* argb32; /* Big-endian 0xAARRGGBB Cairo ARGB32 pixels */
    unsigned width;
    unsigned height;
    double framerate;
} XcDecodedVideoFrame;

/* Decode RIFF/WAVE PCM (8-bit or 16-bit LE -> native PPC32BE int16_t PCM). Returns 1 on success. */
int xc_media_decode_wav(const uint8_t* data, unsigned size, XcDecodedAudio* out);

/* Decode MPEG-1/2 Layer III (MP3 via dr_mp3) -> native PPC32BE int16_t PCM. Returns 1 on success. */
int xc_media_decode_mp3(const uint8_t* data, unsigned size, XcDecodedAudio* out);

/* Synthesize a WebAudio sine wave into native PCM16 (for OscillatorNode / AudioContext). Returns 1 on success. */
int xc_media_synth_sine_pcm16(float freq_hz, unsigned duration_ms, unsigned sample_rate, float gain, XcDecodedAudio* out);

void xc_media_free_audio(XcDecodedAudio* audio);

/* Convert YUV420 planar (BT.601) into Cairo ARGB32 (0xAARRGGBB). */
void xc_media_yuv420_to_argb32(
    const uint8_t* y_plane, unsigned y_stride,
    const uint8_t* u_plane, unsigned u_stride,
    const uint8_t* v_plane, unsigned v_stride,
    unsigned width, unsigned height,
    uint32_t* out_argb32);

/* Decode first video frame from an MPEG-1 stream (pl_mpeg) into Cairo ARGB32. Returns 1 on success. */
int xc_media_decode_mpeg1_first_frame(const uint8_t* data, unsigned size, XcDecodedVideoFrame* out);

void xc_media_free_video_frame(XcDecodedVideoFrame* frame);

#ifdef __cplusplus
}
#endif
