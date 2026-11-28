#include <cinttypes>
#include <cstdio>

#include "camera.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "network.h"
#include "ptz.h"

namespace {
constexpr char kTag[] = "project";

size_t system_status_json(char *buffer, size_t capacity)
{
    multi_heap_info_t internal_ram{};
    multi_heap_info_t psram{};
    heap_caps_get_info(&internal_ram, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    heap_caps_get_info(&psram, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

    const int length = std::snprintf(
        buffer, capacity,
        "\"system\":{\"uptime_s\":%" PRId64
        ",\"internal_heap\":{\"free_bytes\":%zu,\"min_free_bytes\":%zu,\"largest_free_block_bytes\":%zu}"
        ",\"psram_heap\":{\"free_bytes\":%zu,\"min_free_bytes\":%zu,\"largest_free_block_bytes\":%zu}}",
        esp_timer_get_time() / 1000000,
        internal_ram.total_free_bytes, internal_ram.minimum_free_bytes, internal_ram.largest_free_block,
        psram.total_free_bytes, psram.minimum_free_bytes, psram.largest_free_block);
    return length > 0 && static_cast<size_t>(length) < capacity ? static_cast<size_t>(length) : 0;
}
}  // namespace

extern "C" void app_main(void)
{
    ESP_LOGI(kTag, "ESP32-P4 CAM PTZ hub starting");
    ESP_ERROR_CHECK_WITHOUT_ABORT(network_register_status_json(system_status_json));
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
