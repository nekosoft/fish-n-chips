idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES nvs_flash log display input wifi_scan ble_scan behaviour settings scanner ui
)
