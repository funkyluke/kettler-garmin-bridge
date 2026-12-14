# cJSON: bis IDF 5.x als Komponente "json" im IDF, ab IDF 6 als espressif/cjson
# aus dem Component Manager (siehe idf_component.yml).
set(kb_requires nvs_flash esp_adc esp_driver_gpio esp_timer bt esp_wifi esp_netif
                esp_event esp_http_server app_update esp_driver_uart)
if(IDF_VERSION_MAJOR LESS 6)
    list(APPEND kb_requires json)
endif()

idf_component_register(
    SRCS "app_main.c" "config.c" "sensors.c" "ble.c" "hr_out.c" "web.c" "logbuf.c" "hr_uart.c"
    INCLUDE_DIRS "."
    REQUIRES ${kb_requires}
)

# Siehe ble.c: Doppelverbindungs-Pruefung von NimBLE fuer die HF-Verbindung umgehen
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=ble_hs_conn_find_by_addr")
