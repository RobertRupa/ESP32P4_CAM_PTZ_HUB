#include "esp_log.h"

namespace {
constexpr char kTag[] = "project";
}

extern "C" void app_main(void)
{
    ESP_LOGI(kTag, "ESP32-P4 project bootstrap");
    ESP_LOGI(kTag, "No peripherals initialized");
}
