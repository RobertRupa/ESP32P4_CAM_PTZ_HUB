#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "camera.h"
#include "nvs.h"
#include "camera_priv.hpp"
#include "driver/jpeg_encode.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_video_device.h"
#include "esp_video_init.h"
#include "esp_video_ioctl.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "linux/videodev2.h"
#include "sdkconfig.h"

namespace {

constexpr char kTag[] = "camera";
constexpr int kBufferCount = 2;
constexpr int64_t kDemandWindowUs = 1000000;
struct StreamSettings { uint8_t quality, fps, scale; };
StreamSettings s_settings{CONFIG_PTZ_CAMERA_JPEG_QUALITY, CONFIG_PTZ_CAMERA_STREAM_MAX_FPS, 1};
bool valid_stream(int q, int f, int scale) { return (scale == 1 || scale == 2) && q >= 10 && q <= 100 && f >= 1 && f <= 30; }
struct SensorField { const char *key, *label; uint32_t id; };
constexpr SensorField fields[] = {
    {"exposure", "Exposure", V4L2_CID_EXPOSURE}, {"gain", "Gain index", V4L2_CID_GAIN},
    {"exposure_us", "Exposure time", V4L2_CID_EXPOSURE_ABSOLUTE},
    {"ae_level", "Auto exposure target", V4L2_CID_CAMERA_AE_LEVEL},
    {"hflip", "Horizontal flip", V4L2_CID_HFLIP}, {"vflip", "Vertical flip", V4L2_CID_VFLIP}
};

std::mutex s_mu;
std::condition_variable s_cv;
camera_status_t s_status = {};
int64_t s_demand_until_us = 0;
uint32_t s_seq = 0;
int s_front = -1;
uint8_t *s_jpeg[2] = {};
size_t s_jpeg_len[2] = {};
size_t s_jpeg_cap = 0;

int s_fd = -1;
uint8_t *s_frame[kBufferCount] = {};
size_t s_frame_size = 0;  // bytes per input frame expected by the encoder
jpeg_encoder_handle_t s_encoder = nullptr;
jpeg_encode_cfg_t s_enc_cfg = {};

void fourcc_str(uint32_t f, char out[5])
{
    for (int i = 0; i < 4; ++i) {
        const char c = static_cast<char>((f >> (8 * i)) & 0xff);
        out[i] = (c >= 32 && c < 127) ? c : '?';
    }
    out[4] = '\0';
}

// Maps a capture pixel format to the hardware JPEG encoder input and returns
// bytes per pixel, or 0 when the encoder cannot take the format directly.
uint32_t configure_encoder(uint32_t pixfmt, jpeg_encode_cfg_t *cfg)
{
    switch (pixfmt) {
    case V4L2_PIX_FMT_RGB565:
        cfg->src_type = JPEG_ENCODE_IN_FORMAT_RGB565;
        cfg->sub_sample = JPEG_DOWN_SAMPLING_YUV422;
        return 2;
    case V4L2_PIX_FMT_UYVY:
        cfg->src_type = JPEG_ENCODE_IN_FORMAT_YUV422;
        cfg->sub_sample = JPEG_DOWN_SAMPLING_YUV422;
        return 2;
    case V4L2_PIX_FMT_RGB24:
        cfg->src_type = JPEG_ENCODE_IN_FORMAT_RGB888;
        cfg->sub_sample = JPEG_DOWN_SAMPLING_YUV444;
        return 3;
    case V4L2_PIX_FMT_GREY:
        cfg->src_type = JPEG_ENCODE_IN_FORMAT_GRAY;
        cfg->sub_sample = JPEG_DOWN_SAMPLING_GRAY;
        return 1;
    default:
        return 0;
    }
}

void set_state(camera_state_t state, esp_err_t err)
{
    std::lock_guard<std::mutex> lk(s_mu);
    s_status.state = state;
    s_status.error = err;
}

// Compact a dequeued frame before returning it to the capture driver.
void half_frame(uint8_t *pixels, unsigned w, unsigned h, unsigned bpp, bool uyvy)
{
    uint8_t *dst = pixels;
    for (unsigned y = 0; y < h / 2; ++y) {
        const uint8_t *src = pixels + size_t(2 * y) * w * bpp;
        if (uyvy) {
            for (unsigned x = 0; x < w / 4; ++x, src += 8, dst += 4) {
                const uint8_t pair[] = {src[0], src[1], src[6], src[5]};
                memcpy(dst, pair, sizeof(pair));
            }
        } else {
            for (unsigned x = 0; x < w / 2; ++x, src += 2 * bpp, dst += bpp)
                memmove(dst, src, bpp);
        }
    }
}

void capture_task(void *)
{
    int64_t last_encode_us = 0;
    int back = 0;
    bool reported = false;
    for (;;) {
        v4l2_buffer buf = {};
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        if (ioctl(s_fd, VIDIOC_DQBUF, &buf) != 0) {
            if (!reported) {
                ESP_LOGW(kTag, "no frame from sensor within timeout");
                reported = true;
            }
            set_state(CAMERA_STATE_READY, ESP_ERR_TIMEOUT);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        reported = false;

        const int64_t now = esp_timer_get_time();
        bool want;
        int scale;
        {
            std::lock_guard<std::mutex> lk(s_mu);
            s_status.captured++;
            s_status.error = ESP_OK;
            want = now < s_demand_until_us && now - last_encode_us >= 1000000 / s_settings.fps;
            scale = s_settings.scale;
            s_enc_cfg.image_quality = s_settings.quality;
        }
        if (want && buf.index < kBufferCount &&
            buf.bytesused >= s_frame_size) {
            uint32_t out_len = 0;
            // Encode into the buffer readers are not using; publish it by swapping under the lock.
            auto config = s_enc_cfg;
            size_t bytes = s_frame_size;
            if (scale == 2) {
                const unsigned bpp = bytes / (config.width * config.height);
                half_frame(s_frame[buf.index], config.width, config.height, bpp,
                           config.src_type == JPEG_ENCODE_IN_FORMAT_YUV422);
                config.width /= 2;
                config.height /= 2;
                bytes = size_t(config.width) * config.height * bpp;
            }
            const esp_err_t err = jpeg_encoder_process(s_encoder, &config, s_frame[buf.index], bytes,
                                                       s_jpeg[back], s_jpeg_cap, &out_len);
            last_encode_us = now;
            if (err == ESP_OK && out_len > 0) {
                {
                    std::lock_guard<std::mutex> lk(s_mu);
                    s_front = back;
                    s_jpeg_len[back] = out_len;
                    s_seq = s_seq + 1 == 0 ? 1 : s_seq + 1;
                    s_status.encoded++;
                    s_status.last_jpeg_bytes = out_len;
                }
                s_cv.notify_all();
                back ^= 1;
            } else {
                ESP_LOGW(kTag, "JPEG encode failed: %s", esp_err_to_name(err));
                set_state(CAMERA_STATE_READY, err);
            }
        }
        if (ioctl(s_fd, VIDIOC_QBUF, &buf) != 0) {
            ESP_LOGE(kTag, "failed to requeue frame buffer");
            set_state(CAMERA_STATE_ERROR, ESP_FAIL);
            s_cv.notify_all();
            vTaskDelete(nullptr);
        }
    }
}

esp_err_t open_capture()
{
    s_fd = open(ESP_VIDEO_MIPI_CSI_DEVICE_NAME, O_RDWR);
    if (s_fd < 0) {
        return ESP_ERR_NOT_FOUND;
    }

    v4l2_format fmt = {};
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(s_fd, VIDIOC_G_FMT, &fmt) != 0) {
        return ESP_FAIL;
    }
    uint32_t bpp = configure_encoder(fmt.fmt.pix.pixelformat, &s_enc_cfg);
    if (bpp == 0) {
        // RAW sensors go through the ISP, which can output RGB565 instead.
        fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_RGB565;
        if (ioctl(s_fd, VIDIOC_S_FMT, &fmt) != 0 || ioctl(s_fd, VIDIOC_G_FMT, &fmt) != 0) {
            return ESP_ERR_NOT_SUPPORTED;
        }
        bpp = configure_encoder(fmt.fmt.pix.pixelformat, &s_enc_cfg);
        if (bpp == 0) {
            return ESP_ERR_NOT_SUPPORTED;
        }
    }
    const uint32_t w = fmt.fmt.pix.width;
    const uint32_t h = fmt.fmt.pix.height;
    s_enc_cfg.width = w;
    s_enc_cfg.height = h;
    s_enc_cfg.image_quality = CONFIG_PTZ_CAMERA_JPEG_QUALITY;
    s_frame_size = static_cast<size_t>(w) * h * bpp;

    v4l2_streamparm parm = {};
    parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    uint32_t fps = 0;
    if (ioctl(s_fd, VIDIOC_G_PARM, &parm) == 0 && parm.parm.capture.timeperframe.numerator != 0) {
        fps = parm.parm.capture.timeperframe.denominator / parm.parm.capture.timeperframe.numerator;
    }
    esp_cam_sensor_format_t sensor_fmt = {};
    const bool have_mode = ioctl(s_fd, VIDIOC_G_SENSOR_FMT, &sensor_fmt) == 0 && sensor_fmt.name != nullptr;
    const char *sensor = camera_csi_sensor_name();

    {
        std::lock_guard<std::mutex> lk(s_mu);
        s_status.width = w;
        s_status.height = h;
        s_status.sensor_fps = fps;
        fourcc_str(fmt.fmt.pix.pixelformat, s_status.pixel_format);
        snprintf(s_status.sensor, sizeof(s_status.sensor), "%s", sensor ? sensor : "unknown");
        snprintf(s_status.mode, sizeof(s_status.mode), "%s", have_mode ? sensor_fmt.name : "");
    }

    timeval timeout = {.tv_sec = 1, .tv_usec = 0};
    ioctl(s_fd, VIDIOC_S_DQBUF_TIMEOUT, &timeout);

    v4l2_requestbuffers req = {};
    req.count = kBufferCount;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (ioctl(s_fd, VIDIOC_REQBUFS, &req) != 0) {
        return ESP_ERR_NO_MEM;
    }
    for (int i = 0; i < kBufferCount; ++i) {
        v4l2_buffer buf = {};
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;
        if (ioctl(s_fd, VIDIOC_QUERYBUF, &buf) != 0) {
            return ESP_FAIL;
        }
        void *p = mmap(nullptr, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED, s_fd, buf.m.offset);
        if (p == MAP_FAILED || buf.length < s_frame_size) {
            return ESP_ERR_NO_MEM;
        }
        s_frame[i] = static_cast<uint8_t *>(p);
        if (ioctl(s_fd, VIDIOC_QBUF, &buf) != 0) {
            return ESP_FAIL;
        }
    }

    jpeg_encode_engine_cfg_t eng = {};
    eng.timeout_ms = 500;
    if (jpeg_new_encoder_engine(&eng, &s_encoder) != ESP_OK) {
        return ESP_FAIL;
    }
    // Generous output bound: about 4 bits per pixel.
    const size_t want = std::max<size_t>(static_cast<size_t>(w) * h / 2, 64 * 1024);
    jpeg_encode_memory_alloc_cfg_t mem = {};
    mem.buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER;
    for (auto &b : s_jpeg) {
        size_t got = 0;
        b = static_cast<uint8_t *>(jpeg_alloc_encoder_mem(want, &mem, &got));
        if (b == nullptr) {
            return ESP_ERR_NO_MEM;
        }
        s_jpeg_cap = got;
    }

    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(s_fd, VIDIOC_STREAMON, &type) != 0) {
        return ESP_FAIL;
    }
    return ESP_OK;
}

}  // namespace

extern "C" esp_err_t camera_start(void)
{
    nvs_handle_t handle;
    if (nvs_open("camera", NVS_READONLY, &handle) == ESP_OK) {
        StreamSettings saved{};
        size_t len = sizeof(saved);
        if (nvs_get_blob(handle, "stream_v1", &saved, &len) == ESP_OK && len == sizeof(saved)
            && valid_stream(saved.quality, saved.fps, saved.scale)) s_settings = saved;
        nvs_close(handle);
    }
    esp_video_init_csi_config_t csi = {};
    csi.sccb_config.init_sccb = true;
    csi.sccb_config.i2c_config.port = CONFIG_PTZ_CAMERA_SCCB_I2C_PORT;
    csi.sccb_config.i2c_config.scl_pin = static_cast<gpio_num_t>(CONFIG_PTZ_CAMERA_SCCB_SCL_GPIO);
    csi.sccb_config.i2c_config.sda_pin = static_cast<gpio_num_t>(CONFIG_PTZ_CAMERA_SCCB_SDA_GPIO);
    csi.sccb_config.freq = CONFIG_PTZ_CAMERA_SCCB_FREQ_HZ;
    csi.reset_pin = static_cast<gpio_num_t>(CONFIG_PTZ_CAMERA_RESET_GPIO);
    csi.pwdn_pin = static_cast<gpio_num_t>(CONFIG_PTZ_CAMERA_PWDN_GPIO);
    esp_video_init_config_t cfg = {};
    cfg.csi = &csi;

    ESP_LOGI(kTag, "probing MIPI-CSI sensors on I2C%d (SCL GPIO%d, SDA GPIO%d)", CONFIG_PTZ_CAMERA_SCCB_I2C_PORT,
             CONFIG_PTZ_CAMERA_SCCB_SCL_GPIO, CONFIG_PTZ_CAMERA_SCCB_SDA_GPIO);
    esp_err_t err = esp_video_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "video init failed: %s", esp_err_to_name(err));
        set_state(CAMERA_STATE_ERROR, err);
        return err;
    }

    err = open_capture();
    if (err == ESP_ERR_NOT_FOUND) {
        ESP_LOGW(kTag, "no camera sensor detected");
        set_state(CAMERA_STATE_NOT_DETECTED, err);
        return err;
    }
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "capture setup failed: %s", esp_err_to_name(err));
        set_state(CAMERA_STATE_ERROR, err);
        return err;
    }

    camera_status_t st;
    {
        std::lock_guard<std::mutex> lk(s_mu);
        s_status.state = CAMERA_STATE_READY;
        s_status.error = ESP_OK;
        st = s_status;
    }
    if (xTaskCreate(capture_task, "cam_capture", 4096, nullptr, 5, nullptr) != pdPASS) {
        set_state(CAMERA_STATE_ERROR, ESP_ERR_NO_MEM);
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(kTag, "%s detected: %" PRIu32 "x%" PRIu32 " %s, %" PRIu32 " fps, mode %s, JPEG quality %d", st.sensor,
             st.width, st.height, st.pixel_format, st.sensor_fps, st.mode, CONFIG_PTZ_CAMERA_JPEG_QUALITY);
    return ESP_OK;
}

extern "C" void camera_get_status(camera_status_t *out)
{
    std::lock_guard<std::mutex> lk(s_mu);
    *out = s_status;
    out->jpeg_quality = s_settings.quality;
    out->fps_limit = s_settings.fps;
    out->scale = s_settings.scale;
}

extern "C" const char *camera_state_name(camera_state_t state)
{
    switch (state) {
    case CAMERA_STATE_NOT_DETECTED:
        return "not_detected";
    case CAMERA_STATE_ERROR:
        return "error";
    case CAMERA_STATE_READY:
        return "ready";
    default:
        return "off";
    }
}

namespace camera_internal {

esp_err_t wait_jpeg(uint32_t *seq, std::vector<uint8_t> &out, uint32_t timeout_ms)
{
    std::unique_lock<std::mutex> lk(s_mu);
    if (s_status.state != CAMERA_STATE_READY) {
        return ESP_ERR_INVALID_STATE;
    }
    if (*seq == 0) {
        *seq = s_seq;
    }
    s_demand_until_us = std::max(s_demand_until_us, esp_timer_get_time() + kDemandWindowUs);
    const uint32_t start = *seq;
    const bool ok = s_cv.wait_for(lk, std::chrono::milliseconds(timeout_ms), [&] {
        return s_status.state != CAMERA_STATE_READY || (s_seq != start && s_front >= 0);
    });
    if (!ok) {
        return ESP_ERR_TIMEOUT;
    }
    if (s_status.state != CAMERA_STATE_READY) {
        return ESP_ERR_INVALID_STATE;
    }
    out.assign(s_jpeg[s_front], s_jpeg[s_front] + s_jpeg_len[s_front]);
    *seq = s_seq;
    return ESP_OK;
}

bool stream_acquire()
{
    std::lock_guard<std::mutex> lk(s_mu);
    if (s_status.stream_clients >= CONFIG_PTZ_CAMERA_STREAM_MAX_CLIENTS) {
        return false;
    }
    s_status.stream_clients++;
    return true;
}

void stream_release()
{
    std::lock_guard<std::mutex> lk(s_mu);
    if (s_status.stream_clients > 0) {
        s_status.stream_clients--;
    }
}

}  // namespace camera_internal

size_t camera_control_count(void) { return sizeof(fields) / sizeof(fields[0]); }

bool camera_get_control(size_t index, camera_control_t *out)
{
    if (index >= camera_control_count() || s_fd < 0) return false;
    const auto &field = fields[index];
    v4l2_query_ext_ctrl query{};
    query.id = field.id;
    if (ioctl(s_fd, VIDIOC_QUERY_EXT_CTRL, &query) != 0 || query.minimum < INT32_MIN ||
        query.maximum > INT32_MAX || query.step > INT32_MAX ||
        (query.flags & (V4L2_CTRL_FLAG_DISABLED | V4L2_CTRL_FLAG_READ_ONLY))) return false;
    v4l2_ext_control ctrl{};
    ctrl.id = field.id;
    v4l2_ext_controls controls{};
    controls.ctrl_class = V4L2_CTRL_ID2CLASS(field.id);
    controls.count = 1;
    controls.controls = &ctrl;
    if (ioctl(s_fd, VIDIOC_G_EXT_CTRLS, &controls) != 0) return false;
    *out = {field.key, field.label, int(query.minimum), int(query.maximum),
            std::max(1, int(query.step)), ctrl.value};
    return true;
}

esp_err_t camera_set_control(const char *key, int value)
{
    for (size_t i = 0; i < camera_control_count(); ++i) {
        if (strcmp(fields[i].key, key) != 0) continue;
        camera_control_t info;
        if (!camera_get_control(i, &info) || value < info.minimum || value > info.maximum ||
            (int64_t(value) - info.minimum) % info.step) return ESP_ERR_INVALID_ARG;
        v4l2_ext_control ctrl{};
        ctrl.id = fields[i].id;
        ctrl.value = value;
        v4l2_ext_controls controls{};
        controls.ctrl_class = V4L2_CTRL_ID2CLASS(ctrl.id);
        controls.controls = &ctrl;
        controls.count = 1;
        return ioctl(s_fd, VIDIOC_S_EXT_CTRLS, &controls) == 0 ? ESP_OK : ESP_FAIL;
    }
    return ESP_ERR_INVALID_ARG;
}

esp_err_t camera_set_stream(int quality, int fps, int scale)
{
    if (!valid_stream(quality, fps, scale)) return ESP_ERR_INVALID_ARG;
    StreamSettings settings{uint8_t(quality), uint8_t(fps), uint8_t(scale)};
    nvs_handle_t handle;
    esp_err_t err = nvs_open("camera", NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(handle, "stream_v1", &settings, sizeof(settings));
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    if (err == ESP_OK) {
        std::lock_guard<std::mutex> lock(s_mu);
        s_settings = settings;
    }
    return err;
}
