idf_component_register(
    SRCS "ptz.cpp" "ptz_http.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server
    PRIV_REQUIRES camera esp_driver_ledc esp_timer nvs_flash log
)
