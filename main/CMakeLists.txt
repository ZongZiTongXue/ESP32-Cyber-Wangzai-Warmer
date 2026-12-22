idf_component_register(
    SRCS
        "app_main.c"
        "app_state.c"
        "config.c"
        "board_i2c.c"
        "ina219.c"
        "ds18b20.c"
        "heater.c"
        "buttons.c"
        "ui.c"
        "sensor.c"
        "control.c"
        "wifi_mgr.c"
        "weather.c"
        "web_server.c"
        "cloud.c"
        "power.c"
        "flashlight.c"
        "log_capture.c"
        "fault_log.c"
        "reset_log.c"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "www/index.html" "www/app.css" "www/app.js"
        "www/p-thermal.js" "www/p-network.js" "www/p-settings.js" "www/p-adv.js"
    REQUIRES
        u8g2
        esp_driver_i2c
        esp_driver_ledc
        esp_driver_gpio
        esp_driver_tsens
        esp_driver_uart
        esp_lcd
        esp_http_server
        esp_http_client
        esp_websocket_client
        esp-tls
        spi_flash
        esp_app_format
        app_update
        esp_wifi
        esp_netif
        esp_timer
        nvs_flash
        lwip
        mbedtls
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE WANGZAI_VERSION="${PROJECT_VER}")
