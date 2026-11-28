idf_component_register(
    SRCS "network.cpp" "dns_server.cpp" "portal_http.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server
    PRIV_REQUIRES esp_wifi esp_netif esp_event esp_timer nvs_flash lwip log
)
