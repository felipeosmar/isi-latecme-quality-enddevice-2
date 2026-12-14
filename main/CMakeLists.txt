set(srcs
    "main.c"
    "lorawan/lorawan_handler.cpp"
    "sensors/sensor_manager.c"
    "sensors/sht20_driver.c"
    "sensors/sht3x_driver.c"
    "sensors/am2315c_driver.c"
    "payload/cayenne_lpp.c"
    "interface/buzzer.c"
    "interface/status_led.c"
    "config/config_manager.c"
    "identity/device_identity.c"
    "health/health_monitor.c"
    "logs/log_buffer.c"
    "alarm/alarm_manager.c"
    "alarm/alarm_sync.c"
    "alarm/alarm_events.c"
    "alarm/alarm_sync_task.c"
    "interface/button_handler.c"
    "display/boot_status.c"
    "fw_report/fw_contract.c"
    "fw_report/fw_sched.c"
    "fw_report/fw_report.c"
)

if(CONFIG_THERMOCOUPLE_ENABLED)
    list(APPEND srcs "sensors/max6675_driver.c")
endif()

if(CONFIG_OLED_ENABLED)
    list(APPEND srcs "display/oled_display.c")
endif()

if(CONFIG_WIFI_ENABLED)
    list(APPEND srcs
        "wifi/wifi_manager.c"
        "webserver/web_server.c"
        "webserver/handlers/auth.c"
        "webserver/handlers/static_files.c"
        "webserver/handlers/api_files.c"
        "webserver/handlers/api_system.c"
        "webserver/handlers/api_wifi.c"
        "webserver/handlers/api_lorawan.c"
        "webserver/handlers/api_sensors.c"
        "webserver/handlers/api_ota.c"
        "update/auto_updater.c"
        "clock_sync/clock_sync.c"
        "setup/espnow_setup.c"
    )
endif()

if(CONFIG_FUOTA_ENABLED)
    list(APPEND srcs "fuota/fuota_manager.c")
endif()

set(requires
    driver
    nvs_flash
    json
    mbedtls
    esp_timer
    freertos
    app_update
)

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS
        "."
        "lorawan"
        "sensors"
        "payload"
        "display"
        "wifi"
        "webserver"
        "webserver/handlers"
        "config"
        "identity"
        "health"
        "logs"
        "interface"
        "clock_sync"
        "alarm"
        "update"
        "setup"
        "fw_report"
    REQUIRES ${requires}
)

# Conditional WiFi dependencies via target_link_libraries (the documented ESP-IDF
# approach for config-dependent requires — idf_component_register's REQUIRES is
# evaluated during component discovery, before sdkconfig values are available).
if(CONFIG_WIFI_ENABLED)
    target_link_libraries(${COMPONENT_LIB} PUBLIC idf::esp_wifi idf::esp_http_server idf::esp_http_client)
endif()

if(CONFIG_FUOTA_ENABLED)
    target_include_directories(${COMPONENT_LIB} PUBLIC "fuota")
endif()
