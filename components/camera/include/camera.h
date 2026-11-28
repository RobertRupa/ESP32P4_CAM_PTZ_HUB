#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Standalone camera view for manual framing and photography: auto-detects a
 * MIPI-CSI sensor, converts frames with the ISP and encodes JPEG in hardware.
 */

typedef enum {
    CAMERA_STATE_OFF = 0,      /* camera_start() not called */
    CAMERA_STATE_NOT_DETECTED, /* no enabled sensor answered on the SCCB bus */
    CAMERA_STATE_ERROR,        /* sensor found but the capture pipeline failed */
    CAMERA_STATE_READY,
} camera_state_t;

typedef struct {
    camera_state_t state;
    char sensor[24];      /* driver name, e.g. "OV5647" */
    char mode[64];        /* sensor output mode description */
    char pixel_format[5]; /* V4L2 fourcc fed to the JPEG encoder */
    uint32_t width;
    uint32_t height;
    uint32_t sensor_fps;   /* nominal sensor frame rate */
    uint32_t captured;     /* frames received from the sensor */
    uint32_t encoded;      /* JPEG frames produced */
    uint32_t last_jpeg_bytes;
    uint8_t jpeg_quality;
    uint8_t fps_limit;
    uint8_t scale;
    uint8_t stream_clients;
    esp_err_t error;       /* last pipeline error, ESP_OK if none */
} camera_status_t;

/** Probe the SCCB bus, set up capture and start the capture task. Requires PSRAM. */
esp_err_t camera_start(void);
typedef struct {
    const char *key;
    const char *label;
    int minimum, maximum, step, current;
} camera_control_t;
size_t camera_control_count(void);
bool camera_get_control(size_t index, camera_control_t *out);
esp_err_t camera_set_control(const char *key, int value);
esp_err_t camera_set_stream(int quality, int fps, int scale);
void camera_get_status(camera_status_t *out);
const char *camera_state_name(camera_state_t state);

/** Register /api/camera* on the main server and start the MJPEG stream server. */
esp_err_t camera_http_register(httpd_handle_t server);
/** Writes `"camera":{...}` for /api/status; matches network_status_json_fn. */
size_t camera_status_json(char *buf, size_t len);

#ifdef __cplusplus
}
#endif
