#pragma once

#include <cstdint>
#include <vector>

#include "esp_err.h"

extern "C" const char *camera_csi_sensor_name(void);

namespace camera_internal {

/** Wait for a JPEG newer than *seq (0 = the next new frame), copy it into out and update *seq. */
esp_err_t wait_jpeg(uint32_t *seq, std::vector<uint8_t> &out, uint32_t timeout_ms);
/** Reserve a stream slot; false when all CONFIG_PTZ_CAMERA_STREAM_MAX_CLIENTS are in use. */
bool stream_acquire();
void stream_release();

}  // namespace camera_internal
