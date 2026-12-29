idf_component_register(
    SRCS "scanner.c"
    INCLUDE_DIRS "."
    REQUIRES ble_scan wifi_scan behaviour freertos esp_timer log
)
