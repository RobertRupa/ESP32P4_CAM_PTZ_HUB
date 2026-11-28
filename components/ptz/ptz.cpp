#include <cmath>
#include <cstring>

#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "ptz.h"
#include "sdkconfig.h"

namespace {

constexpr char kTag[] = "ptz";
constexpr char kNvsNamespace[] = "ptz";
constexpr char kNvsKey[] = "cfg";
constexpr uint32_t kConfigVersion = 1;

constexpr ledc_mode_t kMode = LEDC_LOW_SPEED_MODE;
constexpr ledc_timer_t kTimer = LEDC_TIMER_0;
constexpr ledc_timer_bit_t kResolution = LEDC_TIMER_14_BIT;
constexpr uint32_t kFrequencyHz = 50;
constexpr uint32_t kPeriodUs = 1000000 / kFrequencyHz;
constexpr uint32_t kDutyMax = (1u << 14) - 1;
constexpr ledc_channel_t kChannel[PTZ_AXIS_COUNT] = {LEDC_CHANNEL_0, LEDC_CHANNEL_1};
constexpr int kGpio[PTZ_AXIS_COUNT] = {CONFIG_PTZ_PAN_GPIO, CONFIG_PTZ_TILT_GPIO};
constexpr int64_t kTickUs = 20000;  // one servo frame

struct StoredConfig {
    uint32_t version;
    ptz_config_t cfg;
};

SemaphoreHandle_t s_lock = nullptr;
esp_timer_handle_t s_tick = nullptr;
ptz_config_t s_cfg = {};
bool s_enabled = false;
float s_current[PTZ_AXIS_COUNT] = {};
float s_target[PTZ_AXIS_COUNT] = {};

class Lock {
public:
    Lock() { xSemaphoreTake(s_lock, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(s_lock); }
    Lock(const Lock &) = delete;
    Lock &operator=(const Lock &) = delete;
};

ptz_config_t default_config()
{
    ptz_config_t c = {};
    for (auto &a : c.axis) {
        a.min_deg = 0.0f;
        a.max_deg = PTZ_TRAVEL_DEG;
        a.home_deg = CONFIG_PTZ_HOME_DEG;
        a.pulse_min_us = CONFIG_PTZ_PULSE_MIN_US;
        a.pulse_max_us = CONFIG_PTZ_PULSE_MAX_US;
        a.invert = false;
    }
    c.speed_dps = CONFIG_PTZ_SPEED_DPS;
    return c;
}

float clamp(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

uint16_t pulse_us(int axis, float deg)
{
    const ptz_axis_config_t &a = s_cfg.axis[axis];
    const float logical = a.invert ? PTZ_TRAVEL_DEG - deg : deg;
    const float span = static_cast<float>(a.pulse_max_us) - static_cast<float>(a.pulse_min_us);
    return static_cast<uint16_t>(std::lround(a.pulse_min_us + span * logical / PTZ_TRAVEL_DEG));
}

// Caller holds s_lock.
void write_outputs()
{
    for (int i = 0; i < PTZ_AXIS_COUNT; ++i) {
        const uint32_t duty = s_enabled ? (pulse_us(i, s_current[i]) * (kDutyMax + 1)) / kPeriodUs : 0;
        ledc_set_duty(kMode, kChannel[i], duty);
        ledc_update_duty(kMode, kChannel[i]);
    }
}

bool is_moving()
{
    return s_enabled && (s_current[0] != s_target[0] || s_current[1] != s_target[1]);
}

// Caller holds s_lock.
void kick()
{
    if (is_moving() && !esp_timer_is_active(s_tick)) {
        esp_timer_start_periodic(s_tick, kTickUs);
    }
}

void on_tick(void *)
{
    Lock lock;
    const float step = s_cfg.speed_dps * static_cast<float>(kTickUs) / 1e6f;
    for (int i = 0; i < PTZ_AXIS_COUNT; ++i) {
        const float d = s_target[i] - s_current[i];
        s_current[i] = std::fabs(d) <= step ? s_target[i] : s_current[i] + (d > 0 ? step : -step);
    }
    write_outputs();
    if (!is_moving()) {
        esp_timer_stop(s_tick);
    }
}

// Caller holds s_lock. After limits change only the target is clamped, so the
// servo ramps back into range at the configured speed instead of jumping.
void clamp_positions()
{
    for (int i = 0; i < PTZ_AXIS_COUNT; ++i) {
        const ptz_axis_config_t &a = s_cfg.axis[i];
        s_target[i] = clamp(s_target[i], a.min_deg, a.max_deg);
        if (!s_enabled) {
            s_current[i] = clamp(s_current[i], a.min_deg, a.max_deg);
        }
    }
}

// Caller holds s_lock. The physical position is unknown while released, so the
// first pulse snaps the servo to the last known position before ramping.
void set_targets(const float target[PTZ_AXIS_COUNT])
{
    for (int i = 0; i < PTZ_AXIS_COUNT; ++i) {
        const ptz_axis_config_t &a = s_cfg.axis[i];
        s_target[i] = clamp(target[i], a.min_deg, a.max_deg);
    }
    if (!s_enabled) {
        s_enabled = true;
        ESP_LOGI(kTag, "outputs enabled");
        write_outputs();
    }
    kick();
}

esp_err_t save_config(const ptz_config_t &cfg)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(kNvsNamespace, NVS_READWRITE, &h), kTag, "nvs open");
    const StoredConfig stored = {kConfigVersion, cfg};
    esp_err_t err = nvs_set_blob(h, kNvsKey, &stored, sizeof(stored));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

ptz_config_t load_config()
{
    nvs_handle_t h;
    StoredConfig stored = {};
    size_t len = sizeof(stored);
    if (nvs_open(kNvsNamespace, NVS_READONLY, &h) == ESP_OK) {
        const esp_err_t err = nvs_get_blob(h, kNvsKey, &stored, &len);
        nvs_close(h);
        if (err == ESP_OK && len == sizeof(stored) && stored.version == kConfigVersion &&
            ptz_config_valid(&stored.cfg)) {
            ESP_LOGI(kTag, "loaded stored configuration");
            return stored.cfg;
        }
        if (err != ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGW(kTag, "stored configuration invalid; using defaults");
        }
    }
    return default_config();
}

}  // namespace

extern "C" bool ptz_config_valid(const ptz_config_t *cfg)
{
    if (cfg == nullptr || !std::isfinite(cfg->speed_dps) || cfg->speed_dps < PTZ_SPEED_MIN_DPS ||
        cfg->speed_dps > PTZ_SPEED_MAX_DPS) {
        return false;
    }
    for (const auto &a : cfg->axis) {
        if (!std::isfinite(a.min_deg) || !std::isfinite(a.max_deg) || !std::isfinite(a.home_deg) ||
            a.min_deg < 0.0f || a.max_deg > PTZ_TRAVEL_DEG || a.min_deg >= a.max_deg ||
            a.home_deg < a.min_deg || a.home_deg > a.max_deg || a.pulse_min_us < PTZ_PULSE_LIMIT_MIN_US ||
            a.pulse_max_us > PTZ_PULSE_LIMIT_MAX_US || a.pulse_min_us >= a.pulse_max_us) {
            return false;
        }
    }
    return true;
}

extern "C" esp_err_t ptz_start(void)
{
    if (s_lock != nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock != nullptr, ESP_ERR_NO_MEM, kTag, "mutex");

    s_cfg = load_config();
    for (int i = 0; i < PTZ_AXIS_COUNT; ++i) {
        s_current[i] = s_target[i] = s_cfg.axis[i].home_deg;
    }

    const ledc_timer_config_t timer = {
        .speed_mode = kMode,
        .duty_resolution = kResolution,
        .timer_num = kTimer,
        .freq_hz = kFrequencyHz,
        .clk_cfg = LEDC_AUTO_CLK,
        .deconfigure = false,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), kTag, "ledc timer");
    for (int i = 0; i < PTZ_AXIS_COUNT; ++i) {
        ledc_channel_config_t ch = {};
        ch.gpio_num = kGpio[i];
        ch.speed_mode = kMode;
        ch.channel = kChannel[i];
        ch.intr_type = LEDC_INTR_DISABLE;
        ch.timer_sel = kTimer;
        ch.duty = 0;  // released: signal held low, no pulses
        ch.hpoint = 0;
        ESP_RETURN_ON_ERROR(ledc_channel_config(&ch), kTag, "ledc channel");
    }

    const esp_timer_create_args_t tick_args = {
        .callback = on_tick,
        .arg = nullptr,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "ptz_tick",
        .skip_unhandled_events = true,
    };
    ESP_RETURN_ON_ERROR(esp_timer_create(&tick_args, &s_tick), kTag, "timer");
    ESP_LOGI(kTag, "pan GPIO%d, tilt GPIO%d, %lu Hz; outputs released until the first command", kGpio[0],
             kGpio[1], static_cast<unsigned long>(kFrequencyHz));
    return ESP_OK;
}

extern "C" esp_err_t ptz_move_to(float pan_deg, float tilt_deg)
{
    ESP_RETURN_ON_FALSE(s_lock != nullptr, ESP_ERR_INVALID_STATE, kTag, "not started");
    if (std::isinf(pan_deg) || std::isinf(tilt_deg) || (std::isnan(pan_deg) && std::isnan(tilt_deg))) {
        return ESP_ERR_INVALID_ARG;
    }
    Lock lock;
    const float t[PTZ_AXIS_COUNT] = {std::isnan(pan_deg) ? s_target[0] : pan_deg,
                                     std::isnan(tilt_deg) ? s_target[1] : tilt_deg};
    set_targets(t);
    return ESP_OK;
}

extern "C" esp_err_t ptz_nudge(float dpan_deg, float dtilt_deg)
{
    ESP_RETURN_ON_FALSE(s_lock != nullptr, ESP_ERR_INVALID_STATE, kTag, "not started");
    if (!std::isfinite(dpan_deg) || !std::isfinite(dtilt_deg) || std::fabs(dpan_deg) > PTZ_TRAVEL_DEG ||
        std::fabs(dtilt_deg) > PTZ_TRAVEL_DEG) {
        return ESP_ERR_INVALID_ARG;
    }
    Lock lock;
    const float t[PTZ_AXIS_COUNT] = {s_target[0] + dpan_deg, s_target[1] + dtilt_deg};
    set_targets(t);
    return ESP_OK;
}

extern "C" esp_err_t ptz_home(void)
{
    ESP_RETURN_ON_FALSE(s_lock != nullptr, ESP_ERR_INVALID_STATE, kTag, "not started");
    Lock lock;
    const float t[PTZ_AXIS_COUNT] = {s_cfg.axis[0].home_deg, s_cfg.axis[1].home_deg};
    set_targets(t);
    return ESP_OK;
}

extern "C" esp_err_t ptz_stop(void)
{
    ESP_RETURN_ON_FALSE(s_lock != nullptr, ESP_ERR_INVALID_STATE, kTag, "not started");
    Lock lock;
    for (int i = 0; i < PTZ_AXIS_COUNT; ++i) {
        s_target[i] = s_current[i];
    }
    return ESP_OK;
}

extern "C" esp_err_t ptz_release(void)
{
    ESP_RETURN_ON_FALSE(s_lock != nullptr, ESP_ERR_INVALID_STATE, kTag, "not started");
    Lock lock;
    esp_timer_stop(s_tick);
    for (int i = 0; i < PTZ_AXIS_COUNT; ++i) {
        s_target[i] = s_current[i];
    }
    if (s_enabled) {
        s_enabled = false;
        ESP_LOGI(kTag, "outputs released");
    }
    write_outputs();
    return ESP_OK;
}

extern "C" void ptz_get_status(ptz_status_t *out)
{
    *out = {};
    if (s_lock == nullptr) {
        return;
    }
    Lock lock;
    out->output_enabled = s_enabled;
    out->moving = is_moving();
    for (int i = 0; i < PTZ_AXIS_COUNT; ++i) {
        out->current_deg[i] = s_current[i];
        out->target_deg[i] = s_target[i];
        out->pulse_us[i] = s_enabled ? pulse_us(i, s_current[i]) : 0;
        out->gpio[i] = kGpio[i];
    }
}

extern "C" void ptz_get_config(ptz_config_t *out)
{
    if (s_lock == nullptr) {
        *out = default_config();
        return;
    }
    Lock lock;
    *out = s_cfg;
}

extern "C" esp_err_t ptz_set_config(const ptz_config_t *cfg)
{
    ESP_RETURN_ON_FALSE(s_lock != nullptr, ESP_ERR_INVALID_STATE, kTag, "not started");
    if (!ptz_config_valid(cfg)) {
        return ESP_ERR_INVALID_ARG;
    }
    ESP_RETURN_ON_ERROR(save_config(*cfg), kTag, "save");
    Lock lock;
    s_cfg = *cfg;
    clamp_positions();
    write_outputs();
    kick();
    ESP_LOGI(kTag, "configuration updated");
    return ESP_OK;
}

extern "C" esp_err_t ptz_reset_config(void)
{
    const ptz_config_t defaults = default_config();
    return ptz_set_config(&defaults);
}
