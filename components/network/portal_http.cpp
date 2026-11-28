#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

#include "esp_http_server.h"
#include "esp_log.h"
#include "network.h"
#include "network_internal.h"

namespace net {
namespace {

constexpr char kTag[] = "portal";
constexpr size_t kMaxBody = 512;
constexpr size_t kMaxExtensions = 4;

httpd_handle_t s_server = nullptr;
network_status_json_fn s_status_ext[kMaxExtensions] = {};
struct PageLink {
    const char *href;
    const char *label;
};
PageLink s_links[kMaxExtensions] = {};

void append_escaped(std::string &out, const char *s, bool json)
{
    for (; *s; ++s) {
        const char c = *s;
        if (json) {
            if (c == '"' || c == '\\') {
                out += '\\';
                out += c;
            } else if (static_cast<unsigned char>(c) < 0x20) {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out += c;
            }
            continue;
        }
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&#39;"; break;
        default: out += c; break;
        }
    }
}

std::string ip_str(esp_ip4_addr_t ip)
{
    char buf[16];
    snprintf(buf, sizeof(buf), IPSTR, IP2STR(&ip));
    return buf;
}

// Decodes application/x-www-form-urlencoded data in place.
void url_decode(char *s)
{
    char *out = s;
    for (; *s; ++s) {
        if (*s == '+') {
            *out++ = ' ';
        } else if (*s == '%' && std::isxdigit(static_cast<unsigned char>(s[1])) &&
                   std::isxdigit(static_cast<unsigned char>(s[2]))) {
            const char hex[3] = {s[1], s[2], '\0'};
            *out++ = static_cast<char>(std::strtol(hex, nullptr, 16));
            s += 2;
        } else {
            *out++ = *s;
        }
    }
    *out = '\0';
}

bool form_value(const char *body, const char *key, char *out, size_t out_len)
{
    if (httpd_query_key_value(body, key, out, out_len) != ESP_OK) {
        out[0] = '\0';
        return false;
    }
    url_decode(out);
    return true;
}

const char kHead[] =
    "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<meta name=\"color-scheme\" content=\"light dark\">";

const char kStyle[] =
    "<style>"
    "body{margin:0;font-family:system-ui,sans-serif;line-height:1.5;background:Canvas;color:CanvasText}"
    "main{max-width:34rem;margin:auto;padding:1rem}"
    "section{border:1px solid GrayText;border-radius:.5rem;padding:1rem;margin-bottom:1rem}"
    "h1{font-size:1.5rem;margin:.5rem 0 1rem}h2{font-size:1.1rem;margin:0 0 .75rem}"
    "dl{display:grid;grid-template-columns:max-content 1fr;gap:.3rem 1rem;margin:0}dt{opacity:.75}dd{margin:0}"
    "label{display:grid;gap:.25rem;margin-bottom:.75rem}"
    "input,select,button{font:inherit;min-height:2.75rem;padding:.4rem .6rem;border-radius:.4rem}"
    "button{cursor:pointer}.row{display:flex;gap:.5rem;flex-wrap:wrap}"
    ".note{font-size:.9rem;opacity:.8}"
    "</style>";

esp_err_t send_html(httpd_req_t *req, const std::string &html)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, html.data(), html.size());
}

esp_err_t redirect(httpd_req_t *req, const char *status, const char *location)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_hdr(req, "Location", location);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, nullptr, 0);
}

esp_err_t handle_index(httpd_req_t *req)
{
    Status st;
    get_status(&st);
    ScanEntry scan[kMaxScanResults];
    const size_t n = get_scan(scan, kMaxScanResults);

    std::string h;
    h.reserve(4096);
    h += kHead;
    if (st.scanning) {
        h += "<meta http-equiv=\"refresh\" content=\"3\">";
    }
    h += "<title>PTZ Hub setup</title>";
    h += kStyle;
    h += "</head><body><main><h1>PTZ Hub</h1>";

    h += "<section aria-labelledby=\"s1\"><h2 id=\"s1\">Status</h2><dl>";
    h += "<dt>Hostname</dt><dd>";
    append_escaped(h, hostname(), false);
    h += ".local</dd><dt>Wi-Fi</dt><dd>";
    if (st.sta_connected) {
        h += "Connected to <b>";
        append_escaped(h, st.sta_ssid, false);
        h += "</b>, " + ip_str(st.sta_ip) + " (" + std::to_string(st.sta_rssi) + " dBm)";
    } else if (st.sta_configured) {
        h += "Connecting to <b>";
        append_escaped(h, st.sta_ssid, false);
        h += "</b>&hellip;";
    } else {
        h += "No network configured";
    }
    h += "</dd><dt>Setup portal</dt><dd>";
    if (st.portal_active) {
        h += "Open (";
        append_escaped(h, st.ap_ssid, false);
        h += ", " + ip_str(st.ap_ip) + ")";
    } else {
        h += "Closed";
    }
    h += "</dd></dl></section>";

    h += "<section aria-labelledby=\"s2\"><h2 id=\"s2\">Wi-Fi network</h2>"
         "<form method=\"post\" action=\"/wifi\"><label for=\"ssid\">Network<select id=\"ssid\" name=\"ssid\">";
    for (size_t i = 0; i < n; ++i) {
        h += "<option value=\"";
        append_escaped(h, scan[i].ssid, false);
        h += "\"";
        if (std::strcmp(scan[i].ssid, st.sta_ssid) == 0) {
            h += " selected";
        }
        h += ">";
        append_escaped(h, scan[i].ssid, false);
        h += " (" + std::to_string(scan[i].rssi) + " dBm" + (scan[i].open ? ", open" : "") + ")</option>";
    }
    h += "<option value=\"\"";
    if (n == 0) {
        h += " selected";
    }
    h += ">Other (enter name below)</option></select></label>"
         "<label for=\"other\">Other network name<input id=\"other\" name=\"other\" maxlength=\"32\" "
         "autocapitalize=\"none\" autocomplete=\"off\"></label>"
         "<label for=\"password\">Password<input id=\"password\" name=\"password\" type=\"password\" "
         "maxlength=\"64\" autocomplete=\"off\"></label>"
         "<p class=\"note\">Leave the password empty for open networks.</p>"
         "<div class=\"row\"><button type=\"submit\">Save and connect</button>"
         "<button type=\"submit\" formaction=\"/scan\" formnovalidate>";
    h += st.scanning ? "Scanning&hellip;" : "Scan again";
    h += "</button></div></form></section>";

    if (st.sta_configured) {
        h += "<section aria-labelledby=\"s3\"><h2 id=\"s3\">Stored network</h2>"
             "<form method=\"post\" action=\"/forget\"><p class=\"note\">Erases the saved credentials "
             "and opens the setup portal.</p><button type=\"submit\">Forget network</button></form></section>";
    }
    for (const auto &link : s_links) {
        if (link.href == nullptr) {
            continue;
        }
        h += "<p><a href=\"";
        append_escaped(h, link.href, false);
        h += "\">";
        append_escaped(h, link.label, false);
        h += "</a></p>";
    }
    h += "<p class=\"note\">Status API: <a href=\"/api/status\">/api/status</a></p></main></body></html>";
    return send_html(req, h);
}

esp_err_t handle_wifi(httpd_req_t *req)
{
    if (req->content_len == 0 || req->content_len >= kMaxBody) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid form size");
    }
    char body[kMaxBody];
    size_t got = 0;
    while (got < req->content_len) {
        const int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (r <= 0) {
            return ESP_FAIL;
        }
        got += r;
    }
    body[got] = '\0';

    char ssid[200];
    char other[200];
    char password[200];
    form_value(body, "ssid", ssid, sizeof(ssid));
    form_value(body, "other", other, sizeof(other));
    form_value(body, "password", password, sizeof(password));
    const char *chosen = other[0] ? other : ssid;

    const esp_err_t err = set_credentials(chosen, password);
    std::memset(password, 0, sizeof(password));
    std::memset(body, 0, sizeof(body));
    if (err == ESP_ERR_INVALID_ARG) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                   "Network name must be 1-32 bytes; password empty or 8-64 characters");
    }
    if (err != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not store credentials");
    }

    std::string h;
    h += kHead;
    h += "<meta http-equiv=\"refresh\" content=\"10;url=/\"><title>Connecting</title>";
    h += kStyle;
    h += "</head><body><main><h1>Connecting</h1><section><p>Saved. Connecting to <b>";
    append_escaped(h, chosen, false);
    h += "</b>.</p><p>Once connected, open <b>http://";
    append_escaped(h, hostname(), false);
    h += ".local/</b> from that network. The setup network stays available briefly so this page can "
         "show the new address.</p><p><a href=\"/\">Back to status</a></p></section></main></body></html>";
    return send_html(req, h);
}

esp_err_t handle_scan(httpd_req_t *req)
{
    request_scan();
    return redirect(req, "303 See Other", "/");
}

esp_err_t handle_forget(httpd_req_t *req)
{
    if (forget_credentials() != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not erase credentials");
    }
    return redirect(req, "303 See Other", "/");
}

esp_err_t handle_status(httpd_req_t *req)
{
    Status st;
    get_status(&st);
    std::string j = "{\"hostname\":\"";
    append_escaped(j, hostname(), true);
    j += "\",\"station\":{\"configured\":";
    j += st.sta_configured ? "true" : "false";
    j += ",\"connected\":";
    j += st.sta_connected ? "true" : "false";
    j += ",\"ssid\":\"";
    append_escaped(j, st.sta_ssid, true);
    j += "\",\"ip\":\"" + (st.sta_connected ? ip_str(st.sta_ip) : std::string()) + "\",\"rssi\":";
    j += st.sta_connected ? std::to_string(st.sta_rssi) : "null";
    j += "},\"portal\":{\"active\":";
    j += st.portal_active ? "true" : "false";
    j += ",\"ssid\":\"";
    append_escaped(j, st.ap_ssid, true);
    j += "\",\"ip\":\"" + (st.portal_active ? ip_str(st.ap_ip) : std::string()) + "\"}";
    for (const auto fn : s_status_ext) {
        if (fn == nullptr) {
            continue;
        }
        char buf[768];
        const size_t n = fn(buf, sizeof(buf));
        if (n > 0 && n < sizeof(buf)) {
            j += ',';
            j.append(buf, n);
        }
    }
    j += '}';
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, j.data(), j.size());
}

// Any unknown URL (including OS connectivity checks) is redirected to the
// portal while it is open, which triggers the captive-portal sign-in prompt.
esp_err_t handle_not_found(httpd_req_t *req, httpd_err_code_t)
{
    Status st;
    get_status(&st);
    if (!st.portal_active) {
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Not found");
    }
    const std::string location = "http://" + ip_str(st.ap_ip) + "/";
    return redirect(req, "302 Found", location.c_str());
}

}  // namespace

esp_err_t portal_http_start()
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.lru_purge_enable = true;
    cfg.max_open_sockets = 7;
    cfg.max_uri_handlers = 24;

    httpd_handle_t server = nullptr;
    // Captive-portal probes (e.g. /generate_204) hit the 404 redirect handler constantly; keep them out of the log.
    esp_log_level_set("httpd_uri", ESP_LOG_ERROR);
    esp_err_t err = httpd_start(&server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "HTTP server start failed: %s", esp_err_to_name(err));
        return err;
    }
    const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = handle_index, .user_ctx = nullptr},
        {.uri = "/wifi", .method = HTTP_POST, .handler = handle_wifi, .user_ctx = nullptr},
        {.uri = "/scan", .method = HTTP_POST, .handler = handle_scan, .user_ctx = nullptr},
        {.uri = "/forget", .method = HTTP_POST, .handler = handle_forget, .user_ctx = nullptr},
        {.uri = "/api/status", .method = HTTP_GET, .handler = handle_status, .user_ctx = nullptr},
    };
    for (const auto &u : uris) {
        httpd_register_uri_handler(server, &u);
    }
    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, handle_not_found);
    s_server = server;
    ESP_LOGI(kTag, "HTTP server listening on port 80");
    return ESP_OK;
}

}  // namespace net

extern "C" httpd_handle_t network_http_server(void)
{
    return net::s_server;
}

extern "C" esp_err_t network_register_status_json(network_status_json_fn fn)
{
    for (auto &slot : net::s_status_ext) {
        if (slot == nullptr) {
            slot = fn;
            return ESP_OK;
        }
    }
    return ESP_ERR_NO_MEM;
}

extern "C" esp_err_t network_register_page_link(const char *href, const char *label)
{
    for (auto &slot : net::s_links) {
        if (slot.href == nullptr) {
            slot = {href, label};
            return ESP_OK;
        }
    }
    return ESP_ERR_NO_MEM;
}
