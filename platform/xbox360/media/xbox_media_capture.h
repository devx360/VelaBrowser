#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Probe connected Xbox 360 camera (Kinect RGB / USB Vision) and microphone (Headset XHV2 / Kinect) */
void xc_hw_media_probe(int* has_cam, int* has_mic, char* cam_name, size_t cam_cap, char* mic_name, size_t mic_cap);

/* Start/read/stop Kinect RGB camera (640x480 -> downscaled RGBA) */
int xc_hw_cam_start(void);
int xc_hw_cam_read_frame_rgba(uint8_t* out_rgba, int w, int h);
void xc_hw_cam_stop(void);

/* Start/read/stop Xbox 360 Headset (XHV2) microphone capture */
int xc_hw_mic_start(void);
int xc_hw_mic_read_bytes(uint8_t* out_buf, int max_bytes);
void xc_hw_mic_stop(void);

/* Read console region from XGetLocale() and return fallback country center lat/lon */
void xc_hw_get_locale_coords(double* out_lat, double* out_lon, char* out_country, size_t cap);

/* Safely mount Hdd1:\ and Usb0:\ symbolic links on modded Xbox 360 consoles & ensure directory exists */
void xc_hw_mount_storage_drives(void);
int xc_hw_ensure_dir(const char* dir_path);

#ifdef __cplusplus
}
#endif
