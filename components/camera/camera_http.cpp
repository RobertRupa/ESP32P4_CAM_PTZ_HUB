#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <charconv>
#include <string>
#include <vector>

#include "camera.h"
#include "camera_priv.hpp"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

namespace {

constexpr char kTag[] = "camera_http";
constexpr char kBoundary[] = "ptzhubframe";
constexpr uint32_t kSnapshotTimeoutMs = 3000;
constexpr uint32_t kStreamFrameTimeoutMs = 2000;
constexpr int kStreamMaxTimeouts = 5;

httpd_handle_t s_stream_server = nullptr;

void append_fmt(std::string &out, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void append_fmt(std::string &out, const char *fmt, ...)
{
    char tmp[160];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n > 0) {
        out.append(tmp, static_cast<size_t>(n) < sizeof(tmp) ? static_cast<size_t>(n) : sizeof(tmp) - 1);
    }
}

void append_json_string(std::string &out, const char *s)
{
    out += '"';
    for (; *s; ++s) {
        const unsigned char c = static_cast<unsigned char>(*s);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c >= 0x20) {
            out += static_cast<char>(c);
        }
    }
    out += '"';
}

std::string status_object()
{
    camera_status_t st;
    camera_get_status(&st);
    std::string j = "{\"state\":";
    append_json_string(j, camera_state_name(st.state));
    j += ",\"sensor\":";
    append_json_string(j, st.sensor);
    j += ",\"mode\":";
    append_json_string(j, st.mode);
    j += ",\"pixel_format\":";
    append_json_string(j, st.pixel_format);
    append_fmt(j,
               ",\"width\":%" PRIu32 ",\"height\":%" PRIu32 ",\"sensor_fps\":%" PRIu32 ",\"captured\":%" PRIu32
               ",\"encoded\":%" PRIu32 ",\"last_jpeg_bytes\":%" PRIu32,
               st.width, st.height, st.sensor_fps, st.captured, st.encoded, st.last_jpeg_bytes);
    append_fmt(j, ",\"stream_clients\":%u,\"stream_max_clients\":%d,\"stream_port\":%d,\"error\":",
               static_cast<unsigned>(st.stream_clients), CONFIG_PTZ_CAMERA_STREAM_MAX_CLIENTS,
               s_stream_server ? CONFIG_PTZ_CAMERA_STREAM_PORT : 0);
    if (st.error == ESP_OK) {
        j += "null";
    } else {
        append_json_string(j, esp_err_to_name(st.error));
    }
    append_fmt(j, ",\"jpeg_quality\":%u,\"fps_limit\":%u,\"scale\":%u", unsigned(st.jpeg_quality), unsigned(st.fps_limit), unsigned(st.scale));
    j += '}';
    return j;
}

esp_err_t handle_status(httpd_req_t *req)
{
    const std::string body = status_object();
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, body.data(), body.size());
}

esp_err_t send_unavailable(httpd_req_t *req, const char *msg)
{
    httpd_resp_set_status(req, "503 Service Unavailable");
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Connection", "close");
    return httpd_resp_sendstr(req, msg);
}

bool wants_download(httpd_req_t *req)
{
    char query[32];
    char value[4];
    return httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
           httpd_query_key_value(query, "download", value, sizeof(value)) == ESP_OK && value[0] == '1';
}

bool number(const char *body, const char *key, int &value)
{
    char text[16];
    if (httpd_query_key_value(body, key, text, sizeof(text)) != ESP_OK) return false;
    const auto end = text + strlen(text);
    const auto parsed = std::from_chars(text, end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

esp_err_t handle_settings(httpd_req_t *req)
{
    char body[96];
    if (!req->content_len || req->content_len >= sizeof(body))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid settings");
    size_t used = 0;
    while (used < req->content_len) {
        int count = httpd_req_recv(req, body + used, req->content_len - used);
        if (count <= 0) return ESP_FAIL;
        used += count;
    }
    body[used] = 0;
    int value, fps, scale;
    char key[24];
    esp_err_t result = ESP_ERR_INVALID_ARG;
    if (httpd_query_key_value(body, "control", key, sizeof(key)) == ESP_OK && number(body, "value", value))
        result = camera_set_control(key, value);
    else if (number(body, "quality", value) && number(body, "fps", fps) && number(body, "scale", scale))
        result = camera_set_stream(value, fps, scale);
    if (result != ESP_OK)
        return httpd_resp_send_err(req, result == ESP_ERR_INVALID_ARG ? HTTPD_400_BAD_REQUEST : HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Camera settings could not be applied");
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/ptz");
    return httpd_resp_send(req, nullptr, 0);
}

esp_err_t handle_snapshot(httpd_req_t *req)
{
    uint32_t seq = 0;
    std::vector<uint8_t> jpeg;
    const esp_err_t err = camera_internal::wait_jpeg(&seq, jpeg, kSnapshotTimeoutMs);
    if (err == ESP_ERR_INVALID_STATE) {
        return send_unavailable(req, "camera not available\n");
    }
    if (err != ESP_OK) {
        return send_unavailable(req, "no frame from camera\n");
    }
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char disposition[64];
    if (wants_download(req)) {
        snprintf(disposition, sizeof(disposition), "attachment; filename=\"ptz-hub-%" PRIu32 ".jpg\"", seq);
        httpd_resp_set_hdr(req, "Content-Disposition", disposition);
    }
    return httpd_resp_send(req, reinterpret_cast<const char *>(jpeg.data()), jpeg.size());
}

// Runs outside the stream server task so several viewers can stream at once.
void send_frames(httpd_req_t *req)
{

    uint32_t seq = 0;
    int timeouts = 0;
    std::vector<uint8_t> jpeg;
    char part[96];
    for (;;) {
        const esp_err_t err = camera_internal::wait_jpeg(&seq, jpeg, kStreamFrameTimeoutMs);
        if (err == ESP_ERR_TIMEOUT && ++timeouts < kStreamMaxTimeouts) {
            continue;
        }
        if (err != ESP_OK) {
            break;
        }
        timeouts = 0;
        const int n = snprintf(part, sizeof(part), "\r\n--%s\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
                               kBoundary, static_cast<unsigned>(jpeg.size()));
        if (httpd_resp_send_chunk(req, part, n) != ESP_OK ||
            httpd_resp_send_chunk(req, reinterpret_cast<const char *>(jpeg.data()), jpeg.size()) != ESP_OK) {
            break;
        }
    }
}

void stream_task(void *arg)
{
    auto *req = static_cast<httpd_req_t *>(arg);
    send_frames(req);
    camera_internal::stream_release();
    httpd_req_async_handler_complete(req);
    vTaskDelete(nullptr);
}

esp_err_t handle_stream(httpd_req_t *req)
{
    camera_status_t st;
    camera_get_status(&st);
    if (st.state != CAMERA_STATE_READY) {
        return send_unavailable(req, "camera not available\n");
    }
    if (!camera_internal::stream_acquire()) {
        return send_unavailable(req, "too many stream viewers\n");
    }
    httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=ptzhubframe");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

    httpd_req_t *async = nullptr;
    if (httpd_req_async_handler_begin(req, &async) != ESP_OK) {
        camera_internal::stream_release();
        return send_unavailable(req, "stream busy\n");
    }
    if (xTaskCreate(stream_task, "cam_stream", 4096, async, 4, nullptr) != pdPASS) {
        camera_internal::stream_release();
        httpd_req_async_handler_complete(async);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t start_stream_server()
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = CONFIG_PTZ_CAMERA_STREAM_PORT;
    cfg.ctrl_port = 32769;
    // One spare socket so an extra viewer still gets a 503 instead of a refused connection.
    cfg.max_open_sockets = CONFIG_PTZ_CAMERA_STREAM_MAX_CLIENTS + 1;
    cfg.max_uri_handlers = 2;
    cfg.lru_purge_enable = false;
    cfg.send_wait_timeout = 2;
    esp_err_t err = httpd_start(&s_stream_server, &cfg);
    if (err != ESP_OK) {
        s_stream_server = nullptr;
        return err;
    }
    const httpd_uri_t stream = {.uri = "/stream", .method = HTTP_GET, .handler = handle_stream, .user_ctx = nullptr};
    return httpd_register_uri_handler(s_stream_server, &stream);
}

}  // namespace

extern "C" esp_err_t camera_http_register(httpd_handle_t server)
{
    if (server == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    const httpd_uri_t handlers[] = {
        {.uri = "/api/camera", .method = HTTP_GET, .handler = handle_status, .user_ctx = nullptr},
        {.uri = "/api/camera/settings", .method = HTTP_POST, .handler = handle_settings, .user_ctx = nullptr},
        {.uri = "/api/camera/snapshot.jpg", .method = HTTP_GET, .handler = handle_snapshot, .user_ctx = nullptr},
    };
    for (const auto &h : handlers) {
        const esp_err_t err = httpd_register_uri_handler(server, &h);
        if (err != ESP_OK) {
            ESP_LOGE(kTag, "register %s failed: %s", h.uri, esp_err_to_name(err));
            return err;
        }
    }

    camera_status_t st;
    camera_get_status(&st);
    if (st.state != CAMERA_STATE_READY) {
        return ESP_OK;
    }
    const esp_err_t err = start_stream_server();
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "stream server on port %d failed: %s", CONFIG_PTZ_CAMERA_STREAM_PORT, esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(kTag, "MJPEG stream on port %d at /stream (max %d viewers)", CONFIG_PTZ_CAMERA_STREAM_PORT,
             CONFIG_PTZ_CAMERA_STREAM_MAX_CLIENTS);
    return ESP_OK;
}

extern "C" size_t camera_status_json(char *buf, size_t len)
{
    const std::string j = "\"camera\":" + status_object();
    if (j.size() + 1 > len) {
        return 0;
    }
    memcpy(buf, j.data(), j.size() + 1);
    return j.size();
}
