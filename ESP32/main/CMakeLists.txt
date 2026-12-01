idf_component_register(
    SRCS "main.cpp" "storage.cpp"
    INCLUDE_DIRS "."
    REQUIRES
        esp_driver_uart
        esp_wifi
        esp_event
        esp_netif
        nvs_flash
        esp_http_server
        lwip
        esp_partition
        esp_timer
)

target_compile_features(
    ${COMPONENT_LIB}
    PRIVATE cxx_std_17
)