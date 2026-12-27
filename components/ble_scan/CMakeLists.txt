idf_component_register(
    SRCS "ble_scan.c"
    INCLUDE_DIRS "."
    REQUIRES bt classifier behaviour remoteid log
)
