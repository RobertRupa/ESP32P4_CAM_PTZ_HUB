#include "camera.h"
#include "esp_log.h"
#include "network.h"
#include "ptz.h"

namespace {
constexpr char kTag[] = "project";
}

extern "C" void app_main(void)
{
    ESP_LOGI(kTag, "ESP32-P4 CAM PTZ hub starting");
    // network_start() initializes NVS, which the PTZ configuration also uses.
    esp_err_t err = network_start();
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "network unavailable: %s", esp_err_to_name(err));
    }
    httpd_handle_t server = network_http_server();

    // Camera and pan/tilt are independent: either may fail without disabling the other.
    err = camera_start();
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "camera unavailable: %s", esp_err_to_name(err));
    }
    network_register_status_json(camera_status_json);
    if (server != nullptr) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(camera_http_register(server));
    }

    err = ptz_start();
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "pan/tilt unavailable: %s", esp_err_to_name(err));
        return;
    }
    network_register_status_json(ptz_status_json);
    network_register_page_link("/ptz", "Camera and pan/tilt");
    if (server != nullptr) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(ptz_http_register(server));
    }
}
