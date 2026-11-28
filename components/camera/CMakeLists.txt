idf_component_register(
    SRCS "camera.cpp" "camera_http.cpp" "sensor_name.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server
    PRIV_REQUIRES esp_driver_jpeg esp_driver_cam esp_timer log nvs_flash
)

# esp_video has no public accessor for the detected sensor's name; sensor_name.c
# uses its private device registry. The dependency is pinned in idf_component.yml.
idf_component_get_property(esp_video_dir espressif__esp_video COMPONENT_DIR)
set_source_files_properties(sensor_name.c PROPERTIES
    INCLUDE_DIRECTORIES "${esp_video_dir}/private_include")
