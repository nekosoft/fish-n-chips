idf_component_register(
    SRCS "ui.c" "list_order.c" "art.gen.c"
    INCLUDE_DIRS "."
    REQUIRES board display input wifi_scan wifi_frames ble_scan scanner classifier behaviour remoteid settings esp_adc driver esp_driver_gpio esp_hw_support esp_app_format log
)
