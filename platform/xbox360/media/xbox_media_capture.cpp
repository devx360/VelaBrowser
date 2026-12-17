#include <xtl.h>
#include <nuiapi.h>
#include <NuiImageCamera.h>
#include <xhv2.h>
#include <stdio.h>
#include <string.h>
#include "xbox_media_capture.h"

extern "C" {
typedef struct _STRING {
    USHORT Length;
    USHORT MaximumLength;
    PCHAR Buffer;
} ANSI_STRING;

LONG __stdcall ObCreateSymbolicLink(ANSI_STRING* SymbolicLinkName, ANSI_STRING* DeviceName);
}

static int g_nui_inited = 0;
static HANDLE g_nui_color_stream = NULL;
static IXHV2Engine* g_xhv2 = NULL;
static int g_mic_started = 0;
static int g_drives_mounted = 0;

static void mount_one(const char* link_name, const char* dev_name)
{
    ANSI_STRING lnk = { (USHORT)strlen(link_name), (USHORT)(strlen(link_name) + 1), (PCHAR)link_name };
    ANSI_STRING dev = { (USHORT)strlen(dev_name),  (USHORT)(strlen(dev_name) + 1),  (PCHAR)dev_name };
    ObCreateSymbolicLink(&lnk, &dev);
}

extern "C" void xc_hw_mount_storage_drives(void)
{
    if (g_drives_mounted) return;
    g_drives_mounted = 1;
    mount_one("\\??\\Hdd1:", "\\Device\\Harddisk0\\Partition1");
    mount_one("\\??\\Usb0:", "\\Device\\Mass0");
    CreateDirectoryA("game:\\Downloads", NULL);
    CreateDirectoryA("Hdd1:\\Downloads", NULL);
    CreateDirectoryA("Usb0:\\Downloads", NULL);
}

extern "C" int xc_hw_ensure_dir(const char* dir_path)
{
    if (!dir_path || !*dir_path) return 0;
    xc_hw_mount_storage_drives();
    if (CreateDirectoryA(dir_path, NULL)) return 1;
    DWORD err = GetLastError();
    if (err == ERROR_ALREADY_EXISTS) return 1;
    // Probe writeability
    char probe[300];
    _snprintf(probe, sizeof(probe) - 1, "%s\\.vela_probe", dir_path);
    probe[sizeof(probe) - 1] = 0;
    FILE* f = fopen(probe, "wb");
    if (f) {
        fclose(f);
        DeleteFileA(probe);
        return 1;
    }
    return 0;
}

extern "C" void xc_hw_media_probe(int* has_cam, int* has_mic, char* cam_name, size_t cam_cap, char* mic_name, size_t mic_cap)
{
    int cam = 0, mic = 0;
    const char* cname = "Xbox 360 Camera (Not Connected)";
    const char* mname = "Xbox 360 Microphone (Not Connected)";

    // 1. Check Kinect sensor status safely without crashing if absent
    if (!g_nui_inited) {
        if (SUCCEEDED(NuiInitialize(NUI_INITIALIZE_FLAG_USES_COLOR, NUI_INITIALIZE_DEFAULT_HARDWARE_THREAD)))
            g_nui_inited = 1;
    }
    if (g_nui_inited) {
        cam = 1;
        cname = "Xbox 360 Kinect RGB Camera (640x480)";
        mic = 1;
        mname = "Xbox 360 Kinect Mic Array (16kHz)";
    }

    // 2. Check Xbox 360 Controller Wired/Wireless Headset via XInput capabilities
    for (DWORD i = 0; i < 4; ++i) {
        XINPUT_CAPABILITIES caps;
        ZeroMemory(&caps, sizeof(caps));
        if (XInputGetCapabilities(i, XINPUT_FLAG_GAMEPAD, &caps) == ERROR_SUCCESS) {
            if (caps.Flags & XINPUT_CAPS_VOICE_SUPPORTED) {
                mic = 1;
                if (!g_nui_inited)
                    mname = "Xbox 360 Controller Wired Headset Mic";
                break;
            }
        }
    }

    if (has_cam) *has_cam = cam;
    if (has_mic) *has_mic = mic;
    if (cam_name && cam_cap > 0) { _snprintf(cam_name, cam_cap - 1, "%s", cname); cam_name[cam_cap - 1] = 0; }
    if (mic_name && mic_cap > 0) { _snprintf(mic_name, mic_cap - 1, "%s", mname); mic_name[mic_cap - 1] = 0; }
}

extern "C" int xc_hw_cam_start(void)
{
    if (!g_nui_inited) {
        if (FAILED(NuiInitialize(NUI_INITIALIZE_FLAG_USES_COLOR, NUI_INITIALIZE_DEFAULT_HARDWARE_THREAD)))
            return 0;
        g_nui_inited = 1;
    }
    if (!g_nui_color_stream) {
        HRESULT hr = NuiImageStreamOpen(
            NUI_IMAGE_TYPE_COLOR,
            NUI_IMAGE_RESOLUTION_640x480,
            0, 2, NULL, &g_nui_color_stream);
        if (FAILED(hr)) {
            g_nui_color_stream = NULL;
            return 0;
        }
    }
    return 1;
}

extern "C" int xc_hw_cam_read_frame_rgba(uint8_t* out_rgba, int w, int h)
{
    if (!g_nui_color_stream || !out_rgba || w <= 0 || h <= 0) return 0;
    const NUI_IMAGE_FRAME* frame = NULL;
    if (FAILED(NuiImageStreamGetNextFrame(g_nui_color_stream, 0, &frame)) || !frame)
        return 0;
    int copied = 0;
    if (frame->pFrameTexture) {
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(frame->pFrameTexture->LockRect(0, &lr, NULL, D3DLOCK_READONLY))) {
            const uint8_t* src = (const uint8_t*)lr.pBits;
            for (int y = 0; y < h; ++y) {
                int sy = (y * 480) / h;
                const uint8_t* srow = src + sy * lr.Pitch;
                uint8_t* drow = out_rgba + y * w * 4;
                for (int x = 0; x < w; ++x) {
                    int sx = (x * 640) / w;
                    // X360 Kinect color frame is X8R8G8B8 big-endian -> RGBA
                    drow[x * 4 + 0] = srow[sx * 4 + 1];
                    drow[x * 4 + 1] = srow[sx * 4 + 2];
                    drow[x * 4 + 2] = srow[sx * 4 + 3];
                    drow[x * 4 + 3] = 255;
                }
            }
            frame->pFrameTexture->UnlockRect(0);
            copied = 1;
        }
    }
    NuiImageStreamReleaseFrame(g_nui_color_stream, frame);
    return copied;
}

extern "C" void xc_hw_cam_stop(void)
{
    g_nui_color_stream = NULL;
}

extern "C" int xc_hw_mic_start(void)
{
    if (g_mic_started) return 1;
    XHV_INIT_PARAMS params;
    ZeroMemory(&params, sizeof(params));
    params.dwMaxRemoteTalkers = 0;
    params.dwMaxLocalTalkers = 1;
    XHV_PROCESSING_MODE local_modes[1] = { XHV_VOICECHAT_MODE };
    params.localTalkerEnabledModes = local_modes;
    params.dwNumLocalTalkerEnabledModes = 1;
    params.pXAudio2 = NULL;
    if (SUCCEEDED(XHV2CreateEngine(&params, NULL, &g_xhv2)) && g_xhv2) {
        g_xhv2->RegisterLocalTalker(0);
        g_xhv2->StartLocalProcessingModes(0, local_modes, 1);
        g_mic_started = 1;
        return 1;
    }
    return 0;
}

extern "C" int xc_hw_mic_read_bytes(uint8_t* out_buf, int max_bytes)
{
    if (!g_mic_started || !g_xhv2 || !out_buf || max_bytes <= 0) return 0;
    DWORD sz = (DWORD)max_bytes;
    DWORD pkts = 0;
    if (SUCCEEDED(g_xhv2->GetLocalChatData(0, out_buf, &sz, &pkts)))
        return (int)sz;
    return 0;
}

extern "C" void xc_hw_mic_stop(void)
{
    if (g_xhv2) {
        g_xhv2->UnregisterLocalTalker(0);
        g_xhv2->Release();
        g_xhv2 = NULL;
    }
    g_mic_started = 0;
}

extern "C" void xc_hw_get_locale_coords(double* out_lat, double* out_lon, char* out_country, size_t cap)
{
    DWORD loc = XGetLocale();
    double lat = 39.8283, lon = -98.5795;
    const char* cc = "US";
    switch (loc) {
    case XC_LOCALE_TURKEY:         lat = 39.9334; lon = 32.8597; cc = "TR"; break;
    case XC_LOCALE_UNITED_STATES:  lat = 39.8283; lon = -98.5795; cc = "US"; break;
    case XC_LOCALE_GREAT_BRITAIN:  lat = 51.5072; lon = -0.1276; cc = "GB"; break;
    case XC_LOCALE_GERMANY:        lat = 52.5200; lon = 13.4050; cc = "DE"; break;
    case XC_LOCALE_FRANCE:         lat = 48.8566; lon = 2.3522; cc = "FR"; break;
    case XC_LOCALE_SPAIN:          lat = 40.4168; lon = -3.7038; cc = "ES"; break;
    case XC_LOCALE_ITALY:          lat = 41.9028; lon = 12.4964; cc = "IT"; break;
    case XC_LOCALE_SAUDI_ARABIA:   lat = 24.7136; lon = 46.6753; cc = "SA"; break;
    case XC_LOCALE_UNITED_ARAB_EMIRATES: lat = 25.2048; lon = 55.2708; cc = "AE"; break;
    case XC_LOCALE_JAPAN:          lat = 35.6762; lon = 139.6503; cc = "JP"; break;
    case XC_LOCALE_CANADA:         lat = 45.4215; lon = -75.6972; cc = "CA"; break;
    case XC_LOCALE_BRAZIL:         lat = -15.7975; lon = -47.8919; cc = "BR"; break;
    case XC_LOCALE_RUSSIAN_FEDERATION: lat = 55.7558; lon = 37.6173; cc = "RU"; break;
    default:                       lat = 39.8283; lon = -98.5795; cc = "US"; break;
    }
    if (out_lat) *out_lat = lat;
    if (out_lon) *out_lon = lon;
    if (out_country && cap > 0) { _snprintf(out_country, cap - 1, "%s", cc); out_country[cap - 1] = 0; }
}
