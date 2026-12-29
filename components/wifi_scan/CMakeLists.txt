idf_component_register(
    SRCS "wifi_scan.c"
    INCLUDE_DIRS "."
    REQUIRES esp_wifi esp_event esp_netif classifier behaviour wifi_frames log
)
