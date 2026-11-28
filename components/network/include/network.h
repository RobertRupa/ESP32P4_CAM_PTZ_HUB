#pragma once

#include <stddef.h>

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Start Wi-Fi station mode with stored credentials, the setup captive portal
 * (open SoftAP + catch-all DNS + HTTP) when no working network is available,
 * and mDNS advertisement of the HTTP service.
 *
 * Non-blocking: connection progress is handled by event callbacks.
 */
esp_err_t network_start(void);

/** HTTP server shared by all web modules, or NULL before network_start() succeeded. */
httpd_handle_t network_http_server(void);

/**
 * Writes one JSON member (for example `"ptz":{...}`) into buf and returns its length,
 * or 0 to omit it. Called from the HTTP server task for GET /api/status.
 */
typedef size_t (*network_status_json_fn)(char *buf, size_t len);

/** Register an extra /api/status member and a link shown on the main page. At most 4 of each. */
esp_err_t network_register_status_json(network_status_json_fn fn);
esp_err_t network_register_page_link(const char *href, const char *label);

#ifdef __cplusplus
}
#endif
