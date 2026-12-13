idf_component_register(
    SRCS
        "main.c"
        "sim_sensors.c"
        "dht11.c"
        "monitor.c"
        "message_format.c"
        "wifi_manager.c"
        "notifier.c"
        "channels_http.c"
        "channel_x.c"
        "channel_smtp.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES
        nvs_flash esp_wifi esp_netif esp_event esp_timer esp_adc driver
        lwip esp-tls esp_http_client mbedtls json
)

# Do not treat harmless "output may be truncated" notes as errors.
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-format-truncation)