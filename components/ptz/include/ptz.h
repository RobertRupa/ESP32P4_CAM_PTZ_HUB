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
 * Manual pan/tilt for camera framing: two RC servos driven by LEDC at 50 Hz.
 * Positions are logical degrees in [0, 180]; every target is clamped to the
 * configured per-axis limits and approached at the configured speed.
 */

#define PTZ_TRAVEL_DEG 180.0f
#define PTZ_PULSE_LIMIT_MIN_US 400
#define PTZ_PULSE_LIMIT_MAX_US 2600
#define PTZ_SPEED_MIN_DPS 5.0f
#define PTZ_SPEED_MAX_DPS 600.0f

typedef enum {
    PTZ_AXIS_PAN = 0,
    PTZ_AXIS_TILT = 1,
    PTZ_AXIS_COUNT = 2,
} ptz_axis_t;

typedef struct {
    float min_deg;
    float max_deg;
    float home_deg;
    uint16_t pulse_min_us; /* pulse at 0 degrees (calibration) */
    uint16_t pulse_max_us; /* pulse at 180 degrees (calibration) */
    bool invert;
} ptz_axis_config_t;

typedef struct {
    ptz_axis_config_t axis[PTZ_AXIS_COUNT];
    float speed_dps;
} ptz_config_t;

typedef struct {
    bool output_enabled; /* false: no pulses, servos unpowered by signal */
    bool moving;
    float current_deg[PTZ_AXIS_COUNT];
    float target_deg[PTZ_AXIS_COUNT];
    uint16_t pulse_us[PTZ_AXIS_COUNT];
    int gpio[PTZ_AXIS_COUNT];
} ptz_status_t;

/** Configure LEDC with outputs released (no pulses) and load the stored config. Requires NVS. */
esp_err_t ptz_start(void);

/** Absolute move; pass NAN for an axis to keep its target. Enables output. */
esp_err_t ptz_move_to(float pan_deg, float tilt_deg);
/** Relative move from the current target. Enables output. */
esp_err_t ptz_nudge(float dpan_deg, float dtilt_deg);
esp_err_t ptz_home(void);
/** Hold at the current position. */
esp_err_t ptz_stop(void);
/** Stop pulses on both channels; the servos stop holding position. */
esp_err_t ptz_release(void);

void ptz_get_status(ptz_status_t *out);
void ptz_get_config(ptz_config_t *out);
/** Validate, apply and persist. Returns ESP_ERR_INVALID_ARG for an invalid config. */
esp_err_t ptz_set_config(const ptz_config_t *cfg);
esp_err_t ptz_reset_config(void);
bool ptz_config_valid(const ptz_config_t *cfg);

/** Register /ptz and /api/ptz* handlers on an existing server. */
esp_err_t ptz_http_register(httpd_handle_t server);
/** Writes `"ptz":{...}` for /api/status; matches network_status_json_fn. */
size_t ptz_status_json(char *buf, size_t len);

#ifdef __cplusplus
}
#endif
