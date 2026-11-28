#include <stddef.h>

#include "esp_cam_sensor.h"
#include "esp_video_device_common.h"

/* Matches CSI_NAME in esp_video's private esp_video_device_internal.h. */
#define CSI_DEVICE_NAME "MIPI-CSI"

const char *camera_csi_sensor_name(void)
{
    esp_video_cam_t cam = {0};
    if (esp_video_device_common_get_video_cam(CSI_DEVICE_NAME, &cam) != ESP_OK || cam.sensor == NULL) {
        return NULL;
    }
    return esp_cam_sensor_get_name(cam.sensor);
}
