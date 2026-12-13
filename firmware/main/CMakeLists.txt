idf_component_register(
    SRCS "app_main.c" "config.c" "sensors.c" "ble.c" "hr_out.c" "web.c"
    INCLUDE_DIRS "."
    REQUIRES nvs_flash esp_adc esp_driver_gpio esp_timer bt esp_wifi esp_netif
             esp_event esp_http_server app_update json
)
