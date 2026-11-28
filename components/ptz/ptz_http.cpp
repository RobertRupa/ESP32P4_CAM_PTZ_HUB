#include <cinttypes>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "camera.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "ptz.h"
#include "sdkconfig.h"

namespace {

constexpr char kTag[] = "ptz_http";
constexpr size_t kMaxBody = 512;
constexpr const char *kAxisName[PTZ_AXIS_COUNT] = {"pan", "tilt"};

void append_fmt(std::string &out, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void append_fmt(std::string &out, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    const int n = vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    if (n > 0) {
        const size_t old = out.size();
        out.resize(old + n + 1);
        vsnprintf(&out[old], n + 1, fmt, ap2);
        out.resize(old + n);
    }
    va_end(ap2);
}

std::string status_json(const ptz_status_t &st)
{
    std::string j;
    append_fmt(j, "{\"output\":\"%s\",\"moving\":%s", st.output_enabled ? "enabled" : "released",
               st.moving ? "true" : "false");
    for (int i = 0; i < PTZ_AXIS_COUNT; ++i) {
        append_fmt(j, ",\"%s\":{\"gpio\":%d,\"current\":%.1f,\"target\":%.1f,\"pulse_us\":%u}", kAxisName[i],
                   st.gpio[i], st.current_deg[i], st.target_deg[i], st.pulse_us[i]);
    }
    j += '}';
    return j;
}

std::string config_json(const ptz_config_t &c)
{
    std::string j;
    append_fmt(j, "{\"speed_dps\":%.1f", c.speed_dps);
    for (int i = 0; i < PTZ_AXIS_COUNT; ++i) {
        const ptz_axis_config_t &a = c.axis[i];
        append_fmt(j,
                   ",\"%s\":{\"min\":%.1f,\"max\":%.1f,\"home\":%.1f,\"pulse_min_us\":%u,\"pulse_max_us\":%u,"
                   "\"invert\":%s}",
                   kAxisName[i], a.min_deg, a.max_deg, a.home_deg, a.pulse_min_us, a.pulse_max_us,
                   a.invert ? "true" : "false");
    }
    j += '}';
    return j;
}

std::string full_json()
{
    ptz_status_t st;
    ptz_config_t cfg;
    ptz_get_status(&st);
    ptz_get_config(&cfg);
    return "{\"status\":" + status_json(st) + ",\"config\":" + config_json(cfg) + "}";
}

esp_err_t send_json(httpd_req_t *req, const char *status, const std::string &body)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, body.data(), body.size());
}

// Plain HTML form submissions navigate the browser; answer them with a redirect
// back to the control page. Scripts and API clients get JSON.
bool wants_html(httpd_req_t *req)
{
    char accept[256] = {};
    const esp_err_t err = httpd_req_get_hdr_value_str(req, "Accept", accept, sizeof(accept));
    return (err == ESP_OK || err == ESP_ERR_HTTPD_RESULT_TRUNC) && std::strstr(accept, "text/html") != nullptr;
}

esp_err_t reply(httpd_req_t *req, esp_err_t result, const char *error)
{
    const bool html = wants_html(req);
    if (result == ESP_OK) {
        if (html) {
            httpd_resp_set_status(req, "303 See Other");
            httpd_resp_set_hdr(req, "Location", "/ptz");
            httpd_resp_set_hdr(req, "Cache-Control", "no-store");
            return httpd_resp_send(req, nullptr, 0);
        }
        return send_json(req, "200 OK", full_json());
    }
    const bool bad_request = result == ESP_ERR_INVALID_ARG;
    const char *msg = bad_request ? error : esp_err_to_name(result);
    if (html) {
        return httpd_resp_send_err(req, bad_request ? HTTPD_400_BAD_REQUEST : HTTPD_500_INTERNAL_SERVER_ERROR,
                                   msg);
    }
    return send_json(req, bad_request ? "400 Bad Request" : "500 Internal Server Error",
                     std::string("{\"error\":\"") + msg + "\"}");
}

// Reads an application/x-www-form-urlencoded body (may be empty).
bool read_body(httpd_req_t *req, char *body)
{
    if (req->content_len >= kMaxBody) {
        return false;
    }
    size_t got = 0;
    while (got < req->content_len) {
        const int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (r <= 0) {
            return false;
        }
        got += r;
    }
    body[got] = '\0';
    return true;
}

enum class Field { Missing, Ok, Invalid };

Field get_float(const char *body, const char *key, float *out)
{
    char v[24];
    if (httpd_query_key_value(body, key, v, sizeof(v)) != ESP_OK || v[0] == '\0') {
        return Field::Missing;
    }
    char *end = nullptr;
    const float f = std::strtof(v, &end);
    if (end == v || *end != '\0' || !std::isfinite(f)) {
        return Field::Invalid;
    }
    *out = f;
    return Field::Ok;
}

#define READ_BODY_OR_FAIL(req, body)                                                                   \
    char body[kMaxBody];                                                                               \
    if (!read_body(req, body)) {                                                                       \
        return reply(req, ESP_ERR_INVALID_ARG, "invalid request body");                                \
    }

esp_err_t handle_get(httpd_req_t *req)
{
    return send_json(req, "200 OK", full_json());
}

esp_err_t handle_move(httpd_req_t *req)
{
    READ_BODY_OR_FAIL(req, body);
    float pan = NAN;
    float tilt = NAN;
    const Field fp = get_float(body, "pan", &pan);
    const Field ft = get_float(body, "tilt", &tilt);
    if (fp == Field::Invalid || ft == Field::Invalid || (fp == Field::Missing && ft == Field::Missing)) {
        return reply(req, ESP_ERR_INVALID_ARG, "pan and/or tilt must be numbers in degrees");
    }
    return reply(req, ptz_move_to(pan, tilt), "invalid position");
}

esp_err_t handle_nudge(httpd_req_t *req)
{
    READ_BODY_OR_FAIL(req, body);
    float dpan = 0.0f;
    float dtilt = 0.0f;
    char dir[8];
    if (httpd_query_key_value(body, "dir", dir, sizeof(dir)) == ESP_OK) {
        float step = 5.0f;
        if (get_float(body, "step", &step) == Field::Invalid || step <= 0.0f || step > PTZ_TRAVEL_DEG) {
            return reply(req, ESP_ERR_INVALID_ARG, "step must be 0-180 degrees");
        }
        if (std::strcmp(dir, "left") == 0) {
            dpan = -step;
        } else if (std::strcmp(dir, "right") == 0) {
            dpan = step;
        } else if (std::strcmp(dir, "up") == 0) {
            dtilt = step;
        } else if (std::strcmp(dir, "down") == 0) {
            dtilt = -step;
        } else {
            return reply(req, ESP_ERR_INVALID_ARG, "dir must be left, right, up or down");
        }
    } else {
        const Field fp = get_float(body, "dpan", &dpan);
        const Field ft = get_float(body, "dtilt", &dtilt);
        if (fp == Field::Invalid || ft == Field::Invalid || (fp == Field::Missing && ft == Field::Missing)) {
            return reply(req, ESP_ERR_INVALID_ARG, "dpan and/or dtilt must be numbers in degrees");
        }
    }
    return reply(req, ptz_nudge(dpan, dtilt), "nudge must be within 180 degrees");
}

esp_err_t handle_home(httpd_req_t *req)
{
    return reply(req, ptz_home(), "");
}

esp_err_t handle_stop(httpd_req_t *req)
{
    return reply(req, ptz_stop(), "");
}

esp_err_t handle_release(httpd_req_t *req)
{
    return reply(req, ptz_release(), "");
}

// Partial update: absent fields keep their current values.
esp_err_t handle_config(httpd_req_t *req)
{
    READ_BODY_OR_FAIL(req, body);
    ptz_config_t cfg;
    ptz_get_config(&cfg);
    bool invalid = get_float(body, "speed", &cfg.speed_dps) == Field::Invalid;
    for (int i = 0; i < PTZ_AXIS_COUNT; ++i) {
        ptz_axis_config_t &a = cfg.axis[i];
        char key[24];
        float v;
        snprintf(key, sizeof(key), "%s_min", kAxisName[i]);
        invalid |= get_float(body, key, &a.min_deg) == Field::Invalid;
        snprintf(key, sizeof(key), "%s_max", kAxisName[i]);
        invalid |= get_float(body, key, &a.max_deg) == Field::Invalid;
        snprintf(key, sizeof(key), "%s_home", kAxisName[i]);
        invalid |= get_float(body, key, &a.home_deg) == Field::Invalid;
        snprintf(key, sizeof(key), "%s_pulse_min", kAxisName[i]);
        Field f = get_float(body, key, &v);
        invalid |= f == Field::Invalid || (f == Field::Ok && (v < 0 || v > 65535));
        if (f == Field::Ok && !invalid) {
            a.pulse_min_us = static_cast<uint16_t>(std::lround(v));
        }
        snprintf(key, sizeof(key), "%s_pulse_max", kAxisName[i]);
        f = get_float(body, key, &v);
        invalid |= f == Field::Invalid || (f == Field::Ok && (v < 0 || v > 65535));
        if (f == Field::Ok && !invalid) {
            a.pulse_max_us = static_cast<uint16_t>(std::lround(v));
        }
        // A checked checkbox precedes the hidden "0" field, so the first value wins.
        snprintf(key, sizeof(key), "%s_invert", kAxisName[i]);
        f = get_float(body, key, &v);
        invalid |= f == Field::Invalid;
        if (f == Field::Ok) {
            a.invert = v != 0.0f;
        }
    }
    if (invalid || !ptz_config_valid(&cfg)) {
        return reply(req, ESP_ERR_INVALID_ARG,
                     "invalid configuration: 0 <= min < max <= 180, home within limits, "
                     "400 <= pulse_min < pulse_max <= 2600 us, speed 5-600 deg/s");
    }
    return reply(req, ptz_set_config(&cfg), "invalid configuration");
}

esp_err_t handle_config_reset(httpd_req_t *req)
{
    return reply(req, ptz_reset_config(), "");
}

const char kPageHead[] =
    "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<meta name=\"color-scheme\" content=\"light dark\"><title>PTZ Hub camera and pan/tilt</title><style>"
    "body{margin:0;font-family:system-ui,sans-serif;line-height:1.5;background:Canvas;color:CanvasText}"
    "main{max-width:72rem;margin:auto;padding:1rem}"
    ".layout{display:grid;gap:0 1rem;align-items:start}"
    "@media(min-width:60rem){.layout{grid-template-columns:minmax(0,3fr) minmax(0,2fr)}.cam{position:sticky;top:1rem}}"
    "figure{margin:0 0 .75rem}figure img{display:block;width:100%;height:auto;background:#000;border-radius:.3rem}"
    "section{border:1px solid GrayText;border-radius:.5rem;padding:1rem;margin-bottom:1rem}"
    "h1{font-size:1.5rem;margin:.5rem 0 1rem}h2{font-size:1.1rem;margin:0 0 .75rem}"
    "h3{font-size:1rem;margin:.5rem 0}"
    "dl{display:grid;grid-template-columns:max-content 1fr;gap:.3rem 1rem;margin:0}dt{opacity:.75}dd{margin:0}"
    "label{display:grid;gap:.25rem;margin-bottom:.75rem}label.check{display:flex;align-items:center;gap:.5rem}"
    "input,select,button{font:inherit;min-height:2.75rem;padding:.4rem .6rem;border-radius:.4rem}"
    "input[type=checkbox]{min-height:auto;width:1.25rem;height:1.25rem}"
    "button{cursor:pointer}.row{display:flex;gap:.5rem;flex-wrap:wrap;align-items:end}"
    ".grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:0 .75rem}"
    ".pad{display:grid;grid-template-columns:repeat(3,3.5rem);gap:.4rem;justify-content:center;margin:.5rem 0}"
    ".pad button{min-width:3.5rem}.note{font-size:.9rem;opacity:.8}"
    "[role=status]{min-height:1.5rem}"
    "</style></head><body><main><h1>Camera and pan/tilt</h1><p><a href=\"/\">&larr; Network status</a></p>";

void append_axis_status(std::string &h, const ptz_status_t &st, int i)
{
    append_fmt(h,
               "<dt>%s (GPIO%d)</dt><dd><span data-v=\"%s.current\">%.1f</span>&deg; &rarr; "
               "<span data-v=\"%s.target\">%.1f</span>&deg;, <span data-v=\"%s.pulse_us\">%u</span> &micro;s</dd>",
               i == 0 ? "Pan" : "Tilt", st.gpio[i], kAxisName[i], st.current_deg[i], kAxisName[i], st.target_deg[i],
               kAxisName[i], st.pulse_us[i]);
}

void append_axis_config(std::string &h, const ptz_axis_config_t &a, int i)
{
    const char *n = kAxisName[i];
    append_fmt(h, "<fieldset><legend>%s</legend><div class=\"grid\">", i == 0 ? "Pan" : "Tilt");
    append_fmt(h, "<label>Min &deg;<input name=\"%s_min\" type=\"number\" min=\"0\" max=\"180\" step=\"0.5\" "
                  "value=\"%.1f\" required></label>", n, a.min_deg);
    append_fmt(h, "<label>Max &deg;<input name=\"%s_max\" type=\"number\" min=\"0\" max=\"180\" step=\"0.5\" "
                  "value=\"%.1f\" required></label>", n, a.max_deg);
    append_fmt(h, "<label>Home &deg;<input name=\"%s_home\" type=\"number\" min=\"0\" max=\"180\" step=\"0.5\" "
                  "value=\"%.1f\" required></label><span></span>", n, a.home_deg);
    append_fmt(h, "<label>Pulse at 0&deg; (&micro;s)<input name=\"%s_pulse_min\" type=\"number\" min=\"400\" "
                  "max=\"2600\" value=\"%u\" required></label>", n, a.pulse_min_us);
    append_fmt(h, "<label>Pulse at 180&deg; (&micro;s)<input name=\"%s_pulse_max\" type=\"number\" min=\"400\" "
                  "max=\"2600\" value=\"%u\" required></label>", n, a.pulse_max_us);
    append_fmt(h, "</div><label class=\"check\"><input name=\"%s_invert\" type=\"checkbox\" value=\"1\"%s>"
                  "Reverse direction</label><input type=\"hidden\" name=\"%s_invert\" value=\"0\"></fieldset>",
               n, a.invert ? " checked" : "", n);
}

// Without JavaScript the image is a still taken at page load; the script
// upgrades it to the MJPEG stream on the camera stream port.
void append_camera_section(std::string &h)
{
    camera_status_t cam;
    camera_get_status(&cam);
    h += "<section class=\"cam\" aria-labelledby=\"s0\"><h2 id=\"s0\">Camera</h2>";
    if (cam.state == CAMERA_STATE_READY) {
        append_fmt(h,
                   "<figure><img id=\"cam\" src=\"/api/camera/snapshot.jpg\" width=\"%" PRIu32 "\" height=\"%" PRIu32
                   "\" alt=\"Camera view\" data-port=\"%d\"></figure>",
                   cam.width, cam.height, CONFIG_PTZ_CAMERA_STREAM_PORT);
        append_fmt(h, "<dl><dt>Sensor</dt><dd>%s, %" PRIu32 "&times;%" PRIu32 " at %" PRIu32 " fps</dd>",
                   cam.sensor, cam.width, cam.height, cam.sensor_fps);
        h += "<dt>View</dt><dd id=\"camv\">Still image</dd></dl>"
             "<div class=\"row\"><a href=\"/api/camera/snapshot.jpg?download=1\" download>Save photo</a>"
             "<a href=\"/ptz\">New still</a></div>";
        h += "<details><summary>Camera and streaming settings</summary>";
        append_fmt(h, "<form method=post action='/api/camera/settings'>"
                   "<label>JPEG quality <input name=quality type=number min=10 max=100 required value=%u></label>"
                   "<label>Frame rate limit <input name=fps type=number min=1 max=30 required value=%u></label>"
                   "<label>JPEG dimensions <select name=scale><option value=1 %s>Native</option><option value=2 %s>Half width and height</option></select></label>"
                   "<button>Save stream settings</button></form>", unsigned(cam.jpeg_quality), unsigned(cam.fps_limit), cam.scale == 1 ? "selected" : "", cam.scale == 2 ? "selected" : "");
        h += "<form method=post action='/api/camera/settings'><input type=hidden name=quality value=45>"
             "<input type=hidden name=fps value=8><input type=hidden name=scale value=2><button>Use low bandwidth (45 / 8 fps)</button></form>";
        for (size_t i = 0; i < camera_control_count(); ++i) {
            camera_control_t c;
            if (!camera_get_control(i, &c)) continue;
            append_fmt(h, "<form method=post action='/api/camera/settings'><input type=hidden name=control value='%s'>"
                       "<label>%s <input type=number name=value min=%d max=%d step=%d required value=%d></label>"
                       "<button>Apply</button></form>", c.key, c.label, c.minimum, c.maximum, c.step, c.current);
        }
        h += "</details>";
    } else {
        append_fmt(h, "<p>Camera %s.</p><p class=\"note\">Connect a supported MIPI-CSI sensor while powered off, "
                      "then restart the hub.</p>",
                   cam.state == CAMERA_STATE_NOT_DETECTED ? "not detected" : "unavailable");
    }
    h += "</section>";
}

// Progressive enhancement: submit forms with fetch and update only the PTZ
// sections; without JavaScript the forms post normally and redirect back.
const char kScript[] =
    "<script>(()=>{"
    "const $=s=>document.querySelectorAll(s),msg=document.getElementById('msg');let poll=0;"
    "const g=(o,p)=>p.split('.').reduce((a,k)=>a&&a[k],o);"
    "function render(d,sync){const s=d.status,c=d.config;"
    "$('[data-v]').forEach(e=>{const v=g(s,e.dataset.v);e.textContent=e.dataset.v.endsWith('pulse_us')?v:v.toFixed(1)});"
    "document.getElementById('out').textContent=s.output=='enabled'?'Holding position':'Released (no pulses)';"
    "document.getElementById('mov').textContent=s.moving?'Moving':'Idle';"
    "const m=document.getElementById('goto');if(sync&&m){m.pan.value=s.pan.target.toFixed(1);m.tilt.value=s.tilt.target.toFixed(1)}"
    "const f=document.getElementById('cfg');if(sync){"
    "f.speed.value=c.speed_dps;for(const a of['pan','tilt']){const x=c[a];"
    "f[a+'_min'].value=x.min;f[a+'_max'].value=x.max;f[a+'_home'].value=x.home;"
    "f[a+'_pulse_min'].value=x.pulse_min_us;f[a+'_pulse_max'].value=x.pulse_max_us;"
    "f.querySelector('input[type=checkbox][name='+a+'_invert]').checked=x.invert}}"
    "clearTimeout(poll);if(s.moving)poll=setTimeout(refresh,200)}"
    "async function call(url,body,sync=true){try{const r=await fetch(url,{method:body?'POST':'GET',body,"
    "headers:{Accept:'application/json'}});const d=await r.json();"
    "if(!r.ok){msg.textContent=d.error||'Request failed';return}msg.textContent='';render(d,sync)}"
    "catch(e){msg.textContent='Connection lost'}}"
    "function refresh(){call('/api/ptz',undefined,false)}"
    "document.addEventListener('submit',e=>{const f=e.target,b=e.submitter;if(!f.matches('[data-ptz]'))return;"
    "e.preventDefault();const fd=new FormData(f);if(b&&b.name)fd.append(b.name,b.value);"
    "call(b&&b.hasAttribute('formaction')?b.formAction:f.action,new URLSearchParams(fd))});"
    "const keys={ArrowLeft:'left',ArrowRight:'right',ArrowUp:'up',ArrowDown:'down'};"
    "document.addEventListener('keydown',e=>{const d=keys[e.key];"
    "if(!d||e.target.closest('input,select,textarea'))return;e.preventDefault();"
    "call('/api/ptz/nudge',new URLSearchParams({dir:d,step:document.getElementById('step').value}))});"
    "const cam=document.getElementById('cam'),camv=document.getElementById('camv');"
    "if(cam){const url=location.protocol+'//'+location.hostname+':'+cam.dataset.port+'/stream';let fails=0,t=0;"
    "const still=()=>{const i=new Image();i.onload=()=>{cam.src=i.src;if(!document.hidden)t=setTimeout(still,1000)};"
    "i.onerror=()=>{t=setTimeout(still,3000)};i.src='/api/camera/snapshot.jpg?t='+Date.now()};"
    "const live=()=>{clearTimeout(t);cam.onerror=()=>{cam.onerror=cam.onload=null;"
    "if(++fails<3){t=setTimeout(live,2000)}else{camv.textContent='Stills every second (stream unavailable)';still()}};"
    "cam.onload=()=>{fails=0;camv.textContent='Live stream'};cam.src=url};"
    "document.addEventListener('visibilitychange',()=>{clearTimeout(t);"
    "if(document.hidden){cam.onerror=cam.onload=null;cam.src='/api/camera/snapshot.jpg?t='+Date.now();camv.textContent='Paused'}"
    "else{fails=0;live()}});live()}"
    "})()</script>";

esp_err_t handle_page(httpd_req_t *req)
{
    ptz_status_t st;
    ptz_config_t cfg;
    ptz_get_status(&st);
    ptz_get_config(&cfg);

    std::string h;
    h.reserve(12000);
    h += kPageHead;
    h += "<div class=\"layout\">";
    append_camera_section(h);
    h += "<div>";

    h += "<section aria-labelledby=\"s1\"><h2 id=\"s1\">Position</h2><dl>";
    append_fmt(h, "<dt>Output</dt><dd id=\"out\">%s</dd><dt>Motion</dt><dd id=\"mov\">%s</dd>",
               st.output_enabled ? "Holding position" : "Released (no pulses)", st.moving ? "Moving" : "Idle");
    append_axis_status(h, st, 0);
    append_axis_status(h, st, 1);
    h += "</dl><p id=\"msg\" role=\"status\" aria-live=\"polite\"></p></section>";

    h += "<section aria-labelledby=\"s2\"><h2 id=\"s2\">Manual control</h2>"
         "<form data-ptz method=\"post\" action=\"/api/ptz/nudge\">"
         "<label for=\"step\">Step<select id=\"step\" name=\"step\">"
         "<option value=\"1\">1&deg;</option><option value=\"5\" selected>5&deg;</option>"
         "<option value=\"15\">15&deg;</option><option value=\"45\">45&deg;</option></select></label>"
         "<div class=\"pad\" role=\"group\" aria-label=\"Direction\">"
         "<span></span><button name=\"dir\" value=\"up\" aria-label=\"Tilt up\">&uarr;</button><span></span>"
         "<button name=\"dir\" value=\"left\" aria-label=\"Pan left\">&larr;</button>"
         "<button formaction=\"/api/ptz/home\" aria-label=\"Home\">&#8962;</button>"
         "<button name=\"dir\" value=\"right\" aria-label=\"Pan right\">&rarr;</button>"
         "<span></span><button name=\"dir\" value=\"down\" aria-label=\"Tilt down\">&darr;</button><span></span>"
         "</div><div class=\"row\"><button formaction=\"/api/ptz/stop\">Stop</button>"
         "<button formaction=\"/api/ptz/release\">Release servos</button></div>"
         "<p class=\"note\">Arrow keys nudge by the selected step when the page has focus.</p></form>"
         "<h3>Go to position</h3><form id=\"goto\" data-ptz method=\"post\" action=\"/api/ptz/move\"><div class=\"row\">";
    append_fmt(h, "<label>Pan &deg;<input name=\"pan\" type=\"number\" min=\"0\" max=\"180\" step=\"0.5\" "
                  "value=\"%.1f\"></label>", st.target_deg[0]);
    append_fmt(h, "<label>Tilt &deg;<input name=\"tilt\" type=\"number\" min=\"0\" max=\"180\" step=\"0.5\" "
                  "value=\"%.1f\"></label>", st.target_deg[1]);
    h += "<label><button type=\"submit\">Move</button></label></div></form></section>";

    h += "<section aria-labelledby=\"s3\"><h2 id=\"s3\">Limits, speed and calibration</h2>"
         "<form id=\"cfg\" data-ptz method=\"post\" action=\"/api/ptz/config\">";
    append_fmt(h, "<label>Speed (&deg;/s)<input name=\"speed\" type=\"number\" min=\"5\" max=\"600\" step=\"1\" "
                  "value=\"%.0f\" required></label>", cfg.speed_dps);
    append_axis_config(h, cfg.axis[0], 0);
    append_axis_config(h, cfg.axis[1], 1);
    h += "<p class=\"note\">Calibrate with a small range first: set the pulse widths that reach each mechanical "
         "end without stalling, then narrow the limits.</p>"
         "<div class=\"row\"><button type=\"submit\">Save</button>"
         "<button formaction=\"/api/ptz/config/reset\" formnovalidate>Restore defaults</button></div>"
         "</form></section></div></div><p class=\"note\">API: <a href=\"/api/ptz\">/api/ptz</a>, "
         "<a href=\"/api/camera\">/api/camera</a></p>";
    h += kScript;
    h += "</main></body></html>";

    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, h.data(), h.size());
}

}  // namespace

extern "C" size_t ptz_status_json(char *buf, size_t len)
{
    ptz_status_t st;
    ptz_get_status(&st);
    const std::string j = "\"ptz\":" + status_json(st);
    if (j.size() >= len) {
        return 0;
    }
    std::memcpy(buf, j.data(), j.size());
    buf[j.size()] = '\0';
    return j.size();
}

extern "C" esp_err_t ptz_http_register(httpd_handle_t server)
{
    if (server == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    const httpd_uri_t uris[] = {
        {.uri = "/ptz", .method = HTTP_GET, .handler = handle_page, .user_ctx = nullptr},
        {.uri = "/api/ptz", .method = HTTP_GET, .handler = handle_get, .user_ctx = nullptr},
        {.uri = "/api/ptz/move", .method = HTTP_POST, .handler = handle_move, .user_ctx = nullptr},
        {.uri = "/api/ptz/nudge", .method = HTTP_POST, .handler = handle_nudge, .user_ctx = nullptr},
        {.uri = "/api/ptz/home", .method = HTTP_POST, .handler = handle_home, .user_ctx = nullptr},
        {.uri = "/api/ptz/stop", .method = HTTP_POST, .handler = handle_stop, .user_ctx = nullptr},
        {.uri = "/api/ptz/release", .method = HTTP_POST, .handler = handle_release, .user_ctx = nullptr},
        {.uri = "/api/ptz/config", .method = HTTP_POST, .handler = handle_config, .user_ctx = nullptr},
        {.uri = "/api/ptz/config/reset", .method = HTTP_POST, .handler = handle_config_reset, .user_ctx = nullptr},
    };
    for (const auto &u : uris) {
        const esp_err_t err = httpd_register_uri_handler(server, &u);
        if (err != ESP_OK) {
            ESP_LOGE(kTag, "register %s: %s", u.uri, esp_err_to_name(err));
            return err;
        }
    }
    return ESP_OK;
}
