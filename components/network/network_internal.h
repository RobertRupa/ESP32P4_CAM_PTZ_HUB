#pragma once

#include <cstddef>
#include <cstdint>

#include "esp_err.h"
#include "esp_netif_ip_addr.h"

namespace net {

constexpr size_t kMaxScanResults = 20;

struct Status {
    bool sta_configured;
    bool sta_connected;
    bool portal_active;
    bool scanning;
    char sta_ssid[33];
    esp_ip4_addr_t sta_ip;
    int8_t sta_rssi;
    char ap_ssid[33];
    esp_ip4_addr_t ap_ip;
};

struct ScanEntry {
    char ssid[33];
    int8_t rssi;
    bool open;
};

const char *hostname();
void get_status(Status *out);
size_t get_scan(ScanEntry *out, size_t max);

// Persist credentials and reconnect. Password may be empty for open networks.
esp_err_t set_credentials(const char *ssid, const char *password);
// Erase stored credentials, disconnect and open the setup portal.
esp_err_t forget_credentials();
void request_scan();

// Catch-all DNS responder for the setup portal. Answers only while active.
esp_err_t dns_server_start();
void dns_server_set_active(bool active, esp_ip4_addr_t answer);

esp_err_t portal_http_start();

}  // namespace net
