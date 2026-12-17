#include <xtl.h>
#include <xaudio2.h>
#include <stdlib.h>
#include <string.h>
#include "xbox_xaudio2_sink.h"

static IXAudio2* g_xa2 = NULL;
static IXAudio2MasteringVoice* g_master = NULL;
static IXAudio2SourceVoice* g_voice = NULL;
static unsigned g_cur_rate = 0;
static unsigned g_cur_ch = 0;
static volatile LONG g_ready = 0;
static volatile LONG g_submitted_frames = 0;

#define XC_AUDIO_RING_SLOTS 4
static short* g_ring_bufs[XC_AUDIO_RING_SLOTS] = { NULL, NULL, NULL, NULL };
static unsigned g_ring_caps[XC_AUDIO_RING_SLOTS] = { 0, 0, 0, 0 };
static unsigned g_ring_idx = 0;

static int ensure_voice(unsigned sample_rate, unsigned channels)
{
    if (!g_xa2 || !g_master)
        return 0;
    if (sample_rate < 8000 || sample_rate > 96000)
        sample_rate = 44100;
    if (channels < 1 || channels > 2)
        channels = 2;

    if (g_voice && g_cur_rate == sample_rate && g_cur_ch == channels)
        return 1;

    if (g_voice) {
        g_voice->Stop(0);
        g_voice->FlushSourceBuffers();
        g_voice->DestroyVoice();
        g_voice = NULL;
    }

    WAVEFORMATEX wfx;
    ZeroMemory(&wfx, sizeof(wfx));
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = (WORD)channels;
    wfx.nSamplesPerSec = sample_rate;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = (WORD)(channels * 2);
    wfx.nAvgBytesPerSec = sample_rate * wfx.nBlockAlign;

    if (FAILED(g_xa2->CreateSourceVoice(&g_voice, &wfx))) {
        g_voice = NULL;
        return 0;
    }
    g_voice->Start(0);
    g_cur_rate = sample_rate;
    g_cur_ch = channels;
    return 1;
}

static volatile LONG g_audio_lock_state = 0;
static CRITICAL_SECTION g_audio_lock;

static void ensure_audio_lock(void)
{
    if (InterlockedCompareExchange(&g_audio_lock_state, 0, 0) == 2)
        return;
    if (InterlockedCompareExchange(&g_audio_lock_state, 1, 0) == 0) {
        InitializeCriticalSection(&g_audio_lock);
        InterlockedExchange(&g_audio_lock_state, 2);
    } else {
        while (InterlockedCompareExchange(&g_audio_lock_state, 2, 2) != 2)
            Sleep(0);
    }
}

extern "C" int xc_audio_init(void)
{
    ensure_audio_lock();
    EnterCriticalSection(&g_audio_lock);
    if (g_ready) {
        LeaveCriticalSection(&g_audio_lock);
        return 1;
    }
    if (FAILED(XAudio2Create(&g_xa2, 0, XAUDIO2_DEFAULT_PROCESSOR)) || !g_xa2) {
        g_xa2 = NULL;
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    }
    if (FAILED(g_xa2->CreateMasteringVoice(&g_master)) || !g_master) {
        g_xa2->Release();
        g_xa2 = NULL;
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    }
    if (!ensure_voice(44100, 2)) {
        g_master->DestroyVoice();
        g_master = NULL;
        g_xa2->Release();
        g_xa2 = NULL;
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    }
    InterlockedExchange(&g_ready, 1);
    LeaveCriticalSection(&g_audio_lock);
    return 1;
}

extern "C" int xc_audio_submit_pcm16(const short* pcm, unsigned num_frames, unsigned sample_rate, unsigned channels)
{
    if (!pcm || num_frames == 0)
        return 0;
    if (channels < 1 || channels > 2)
        channels = 2;
    if (num_frames > 0x10000000u / (channels * (unsigned)sizeof(short)))
        return 0;
    if (!g_ready && !xc_audio_init())
        return 0;

    ensure_audio_lock();
    EnterCriticalSection(&g_audio_lock);
    if (!ensure_voice(sample_rate, channels)) {
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    }

    /* Never overwrite or realloc a ring slot still queued in XAudio2 DMA! */
    XAUDIO2_VOICE_STATE st;
    g_voice->GetState(&st);
    if (st.BuffersQueued >= XC_AUDIO_RING_SLOTS) {
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    }

    unsigned total_samples = num_frames * channels;
    unsigned bytes = total_samples * sizeof(short);
    unsigned slot = g_ring_idx % XC_AUDIO_RING_SLOTS;

    if (g_ring_caps[slot] < bytes) {
        short* nb = (short*)realloc(g_ring_bufs[slot], bytes);
        if (!nb) {
            LeaveCriticalSection(&g_audio_lock);
            return 0;
        }
        g_ring_bufs[slot] = nb;
        g_ring_caps[slot] = bytes;
    }
    memcpy(g_ring_bufs[slot], pcm, bytes);

    XAUDIO2_BUFFER buf;
    ZeroMemory(&buf, sizeof(buf));
    buf.AudioBytes = bytes;
    buf.pAudioData = (const BYTE*)g_ring_bufs[slot];

    if (FAILED(g_voice->SubmitSourceBuffer(&buf))) {
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    }

    g_ring_idx++;
    InterlockedExchangeAdd(&g_submitted_frames, (LONG)num_frames);
    LeaveCriticalSection(&g_audio_lock);
    return 1;
}

extern "C" void xc_audio_set_volume(float volume)
{
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    if (g_master)
        g_master->SetVolume(volume);
}

extern "C" void xc_audio_stop(void)
{
    if (g_voice) {
        g_voice->Stop(0);
        g_voice->FlushSourceBuffers();
        g_voice->Start(0);
    }
}

extern "C" int xc_audio_is_ready(void)
{
    return g_ready ? 1 : 0;
}

extern "C" unsigned xc_audio_submitted_frames(void)
{
    return (unsigned)g_submitted_frames;
}
