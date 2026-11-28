#include <cstdio>
#include <cstring>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mdns.h"
#include "network.h"
#include "network_internal.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

ESP_EVENT_DEFINE_BASE(HUB_NET_EVENT);

namespace net {
namespace {

constexpr char kTag[] = "network";
constexpr char kNvsNamespace[] = "net";
constexpr char kKeySsid[] = "ssid";
constexpr char kKeyPass[] = "pass";

// Control requests are serialized through the default event loop so that all
// Wi-Fi state changes happen on one task.
enum : int32_t {
    kEvApplyCredentials,
    kEvForget,
    kEvScan,
    kEvReconnect,
    kEvClosePortal,
};

SemaphoreHandle_t s_lock;
esp_netif_t *s_sta_netif;
esp_netif_t *s_ap_netif;
esp_timer_handle_t s_reconnect_timer;
esp_timer_handle_t s_close_portal_timer;
bool s_wifi_started;
int s_retries;

Status s_status;
char s_password[65];
ScanEntry s_scan[kMaxScanResults];
size_t s_scan_count;
wifi_ap_record_t s_scan_records[kMaxScanResults];

struct Guard {
    Guard() { xSemaphoreTake(s_lock, portMAX_DELAY); }
    ~Guard() { xSemaphoreGive(s_lock); }
};

void post(int32_t id)
{
    esp_event_post(HUB_NET_EVENT, id, nullptr, 0, portMAX_DELAY);
}

void load_credentials()
{
    Guard g;
    s_status.sta_configured = false;
    s_status.sta_ssid[0] = '\0';
    s_password[0] = '\0';
    nvs_handle_t h;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t ssid_len = sizeof(s_status.sta_ssid);
    size_t pass_len = sizeof(s_password);
    if (nvs_get_str(h, kKeySsid, s_status.sta_ssid, &ssid_len) == ESP_OK && s_status.sta_ssid[0] != '\0') {
        if (nvs_get_str(h, kKeyPass, s_password, &pass_len) != ESP_OK) {
            s_password[0] = '\0';
        }
        s_status.sta_configured = true;
    }
    nvs_close(h);
}

void apply_sta_config()
{
    wifi_config_t cfg = {};
    {
        Guard g;
        std::strncpy(reinterpret_cast<char *>(cfg.sta.ssid), s_status.sta_ssid, sizeof(cfg.sta.ssid));
        std::strncpy(reinterpret_cast<char *>(cfg.sta.password), s_password, sizeof(cfg.sta.password));
        cfg.sta.threshold.authmode = s_password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    }
    cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_config(WIFI_IF_STA, &cfg));
}

void start_scan()
{
    if (!s_wifi_started) {
        return;
    }
    wifi_scan_config_t scan = {};
    scan.show_hidden = false;
    const esp_err_t err = esp_wifi_scan_start(&scan, false);
    Guard g;
    s_status.scanning = err == ESP_OK;
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "scan not started: %s", esp_err_to_name(err));
    }
}

void open_portal()
{
    {
        Guard g;
        if (s_status.portal_active) {
            return;
        }
    }
    esp_timer_stop(s_close_portal_timer);
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_mode(WIFI_MODE_APSTA));

    wifi_config_t ap = {};
    char ssid[33];
    {
        Guard g;
        std::strncpy(ssid, s_status.ap_ssid, sizeof(ssid));
    }
    std::strncpy(reinterpret_cast<char *>(ap.ap.ssid), ssid, sizeof(ap.ap.ssid));
    ap.ap.ssid_len = std::strlen(ssid);
    ap.ap.channel = 1;
    ap.ap.authmode = WIFI_AUTH_OPEN;
    ap.ap.max_connection = 4;
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_config(WIFI_IF_AP, &ap));

    esp_netif_ip_info_t ip = {};
    esp_netif_get_ip_info(s_ap_netif, &ip);
    dns_server_set_active(true, ip.ip);
    {
        Guard g;
        s_status.portal_active = true;
        s_status.ap_ip = ip.ip;
    }
    ESP_LOGI(kTag, "setup portal open: SSID \"%s\", http://" IPSTR "/", ssid, IP2STR(&ip.ip));
    start_scan();
}

void close_portal()
{
    {
        Guard g;
        if (!s_status.portal_active) {
            return;
        }
        s_status.portal_active = false;
    }
    dns_server_set_active(false, {});
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_LOGI(kTag, "setup portal closed");
}

void on_scan_done()
{
    uint16_t n = kMaxScanResults;
    if (esp_wifi_scan_get_ap_records(&n, s_scan_records) != ESP_OK) {
        n = 0;
    }
    Guard g;
    s_scan_count = 0;
    for (uint16_t i = 0; i < n; ++i) {
        const auto *ssid = reinterpret_cast<const char *>(s_scan_records[i].ssid);
        if (ssid[0] == '\0') {
            continue;
        }
        bool duplicate = false;
        for (size_t j = 0; j < s_scan_count; ++j) {
            if (std::strcmp(s_scan[j].ssid, ssid) == 0) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        ScanEntry &e = s_scan[s_scan_count++];
        std::strncpy(e.ssid, ssid, sizeof(e.ssid) - 1);
        e.ssid[sizeof(e.ssid) - 1] = '\0';
        e.rssi = s_scan_records[i].rssi;
        e.open = s_scan_records[i].authmode == WIFI_AUTH_OPEN;
    }
    s_status.scanning = false;
}

void on_wifi_event(void *, esp_event_base_t, int32_t id, void *data)
{
    switch (id) {
    case WIFI_EVENT_STA_START: {
        s_wifi_started = true;
        bool configured, portal;
        {
            Guard g;
            configured = s_status.sta_configured;
            portal = s_status.portal_active;
        }
        if (configured) {
            esp_wifi_connect();
        }
        if (portal) {
            start_scan();
        }
        break;
    }
    case WIFI_EVENT_STA_DISCONNECTED: {
        const auto *ev = static_cast<wifi_event_sta_disconnected_t *>(data);
        bool configured;
        {
            Guard g;
            s_status.sta_connected = false;
            s_status.sta_ip.addr = 0;
            configured = s_status.sta_configured;
        }
        if (!configured) {
            break;
        }
        ESP_LOGW(kTag, "station disconnected (reason %d)", ev ? ev->reason : -1);
        if (s_retries < CONFIG_HUB_STA_MAX_RETRY) {
            ++s_retries;
            esp_wifi_connect();
        } else {
            open_portal();
            if (!esp_timer_is_active(s_reconnect_timer)) {
                esp_timer_start_once(s_reconnect_timer, CONFIG_HUB_STA_RETRY_INTERVAL_S * 1000000ULL);
            }
        }
        break;
    }
    case WIFI_EVENT_SCAN_DONE:
        on_scan_done();
        break;
    case WIFI_EVENT_AP_STACONNECTED:
        ESP_LOGI(kTag, "portal client connected");
        break;
    default:
        break;
    }
}

void on_ip_event(void *, esp_event_base_t, int32_t id, void *data)
{
    if (id != IP_EVENT_STA_GOT_IP) {
        return;
    }
    const auto *ev = static_cast<ip_event_got_ip_t *>(data);
    s_retries = 0;
    esp_timer_stop(s_reconnect_timer);
    wifi_ap_record_t info = {};
    const bool have_info = esp_wifi_sta_get_ap_info(&info) == ESP_OK;
    bool portal;
    {
        Guard g;
        s_status.sta_connected = true;
        s_status.sta_ip = ev->ip_info.ip;
        s_status.sta_rssi = have_info ? info.rssi : 0;
        portal = s_status.portal_active;
    }
    ESP_LOGI(kTag, "connected, IP " IPSTR ", http://%s.local/", IP2STR(&ev->ip_info.ip), hostname());
    if (portal) {
        if (CONFIG_HUB_PORTAL_GRACE_S == 0) {
            close_portal();
        } else {
            esp_timer_stop(s_close_portal_timer);
            esp_timer_start_once(s_close_portal_timer, CONFIG_HUB_PORTAL_GRACE_S * 1000000ULL);
        }
    }
}

void on_control_event(void *, esp_event_base_t, int32_t id, void *)
{
    switch (id) {
    case kEvApplyCredentials: {
        load_credentials();
        s_retries = 0;
        esp_timer_stop(s_reconnect_timer);
        bool connected;
        {
            Guard g;
            connected = s_status.sta_connected;
        }
        apply_sta_config();
        if (connected) {
            esp_wifi_disconnect();  // the disconnect handler reconnects with the new config
        } else {
            esp_wifi_connect();
        }
        break;
    }
    case kEvForget: {
        load_credentials();
        esp_timer_stop(s_reconnect_timer);
        esp_wifi_disconnect();
        apply_sta_config();
        open_portal();
        break;
    }
    case kEvScan:
        start_scan();
        break;
    case kEvReconnect: {
        bool connected;
        {
            Guard g;
            connected = s_status.sta_connected || !s_status.sta_configured;
        }
        if (!connected) {
            esp_wifi_connect();
        }
        break;
    }
    case kEvClosePortal: {
        bool connected;
        {
            Guard g;
            connected = s_status.sta_connected;
        }
        if (connected) {
            close_portal();
        }
        break;
    }
    default:
        break;
    }
}

esp_err_t init_nvs()
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(kTag, "erasing NVS partition (%s)", esp_err_to_name(err));
        ESP_RETURN_ON_ERROR(nvs_flash_erase(), kTag, "nvs erase");
        err = nvs_flash_init();
    }
    return err;
}

void start_mdns()
{
    esp_err_t err = mdns_init();
    if (err == ESP_OK) {
        mdns_hostname_set(hostname());
        mdns_instance_name_set("PTZ Hub");
        mdns_txt_item_t txt[] = {{"path", "/"}};
        err = mdns_service_add("PTZ Hub", "_http", "_tcp", 80, txt, 1);
    }
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "mDNS unavailable: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(kTag, "mDNS: %s.local, _http._tcp port 80", hostname());
    }
}

}  // namespace

const char *hostname()
{
    return CONFIG_HUB_HOSTNAME;
}

void get_status(Status *out)
{
    Guard g;
    *out = s_status;
}

size_t get_scan(ScanEntry *out, size_t max)
{
    Guard g;
    const size_t n = s_scan_count < max ? s_scan_count : max;
    std::memcpy(out, s_scan, n * sizeof(ScanEntry));
    return n;
}

esp_err_t set_credentials(const char *ssid, const char *password)
{
    const size_t ssid_len = std::strlen(ssid);
    const size_t pass_len = std::strlen(password);
    if (ssid_len == 0 || ssid_len > 32 || (pass_len != 0 && (pass_len < 8 || pass_len > 64))) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_str(h, kKeySsid, ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(h, kKeyPass, password);
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err == ESP_OK) {
        ESP_LOGI(kTag, "credentials saved for \"%s\"", ssid);
        post(kEvApplyCredentials);
    }
    return err;
}

esp_err_t forget_credentials()
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    nvs_erase_all(h);
    err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) {
        ESP_LOGI(kTag, "credentials erased");
        post(kEvForget);
    }
    return err;
}

void request_scan()
{
    post(kEvScan);
}

}  // namespace net

using namespace net;

extern "C" esp_err_t network_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    ESP_RETURN_ON_ERROR(init_nvs(), kTag, "nvs init");
    ESP_RETURN_ON_ERROR(esp_netif_init(), kTag, "netif init");
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }

    s_sta_netif = esp_netif_create_default_wifi_sta();
    s_ap_netif = esp_netif_create_default_wifi_ap();
    esp_netif_set_hostname(s_sta_netif, hostname());

    const esp_timer_create_args_t reconnect_args = {
        .callback = [](void *) { post(kEvReconnect); },
        .arg = nullptr,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "net_reconnect",
        .skip_unhandled_events = true,
    };
    const esp_timer_create_args_t close_args = {
        .callback = [](void *) { post(kEvClosePortal); },
        .arg = nullptr,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "net_close_portal",
        .skip_unhandled_events = true,
    };
    ESP_RETURN_ON_ERROR(esp_timer_create(&reconnect_args, &s_reconnect_timer), kTag, "timer");
    ESP_RETURN_ON_ERROR(esp_timer_create(&close_args, &s_close_portal_timer), kTag, "timer");

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    // Forwarded to the ESP32-C6, whose firmware does not initialize NVS; credentials live in host NVS instead.
    init.nvs_enable = 0;
    err = esp_wifi_init(&init);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "Wi-Fi init failed (%s); check the ESP32-C6 ESP-Hosted firmware", esp_err_to_name(err));
        return err;
    }
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), kTag, "storage");

    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, nullptr), kTag, "evt");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_ip_event, nullptr), kTag, "evt");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(HUB_NET_EVENT, ESP_EVENT_ANY_ID, on_control_event, nullptr), kTag,
                        "evt");

    uint8_t mac[6] = {};
    // The ESP32-P4 has no native Wi-Fi MAC; ask the ESP32-C6, falling back to the P4 base MAC.
    if (esp_wifi_get_mac(WIFI_IF_AP, mac) != ESP_OK || (mac[4] == 0 && mac[5] == 0)) {
        esp_efuse_mac_get_default(mac);
    }
    snprintf(s_status.ap_ssid, sizeof(s_status.ap_ssid), "%s-%02X%02X", CONFIG_HUB_AP_SSID_PREFIX, mac[4], mac[5]);

    load_credentials();
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), kTag, "mode");
    bool configured;
    {
        Guard g;
        configured = s_status.sta_configured;
    }
    if (configured) {
        apply_sta_config();
        ESP_LOGI(kTag, "connecting to stored network \"%s\"", s_status.sta_ssid);
    } else {
        ESP_LOGI(kTag, "no stored network");
        open_portal();
    }

    ESP_RETURN_ON_ERROR(dns_server_start(), kTag, "dns");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), kTag, "wifi start");
    ESP_RETURN_ON_ERROR(portal_http_start(), kTag, "http");
    start_mdns();
    return ESP_OK;
}
