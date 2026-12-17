#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize Xbox 360 XAudio2 hardware mastering + streaming source voice. Returns 1 on success. */
int xc_audio_init(void);

/* Submit interleaved 16-bit native-endian PCM frames to XAudio2. Returns 1 on success. */
int xc_audio_submit_pcm16(const short* pcm, unsigned num_frames, unsigned sample_rate, unsigned channels);

/* Set master playback volume [0.0f .. 1.0f] */
void xc_audio_set_volume(float volume);

/* Stop and flush queued audio buffers */
void xc_audio_stop(void);

/* Status queries for diagnostics/tests */
int xc_audio_is_ready(void);
unsigned xc_audio_submitted_frames(void);

#ifdef __cplusplus
}
#endif
