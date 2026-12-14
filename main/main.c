/**
 * @file main.c
 * @brief ESP32 LoRaWAN End Device - Sensor Data Collection for ChirpStack
 *
 * This application provides:
 * - LoRaWAN communication via OTAA to ChirpStack
 * - Sensor data collection (temperature, humidity, thermocouple)
 * - CayenneLPP payload encoding
 * - OLED display for status
 * - Web interface for configuration and monitoring
 * - WiFi AP/STA mode
 * - JSON-based configuration storage
 */

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_err.h"
#include "driver/gpio.h"

#include "config_manager.h"
#include "health_monitor.h"
#include "log_buffer.h"
#include "sensor_manager.h"
#include "lorawan_handler.h"
#include "cayenne_lpp.h"
#include "buzzer.h"
#include "status_led.h"
#include "alarm_manager.h"
#include "alarm_events.h"
#include "alarm_sync.h"
#include "alarm_sync_task.h"
#include "button_handler.h"
#include "boot_status.h"
#include "fw_report.h"

#if CONFIG_WIFI_ENABLED
#include "wifi_manager.h"
#include "web_server.h"
#include "clock_sync.h"
#include "auto_updater.h"
#include "espnow_setup.h"
#endif

#if CONFIG_OLED_ENABLED
#include "oled_display.h"
#endif

#if CONFIG_FUOTA_ENABLED
#include "fuota_manager.h"
#endif

static const char *TAG = "MAIN";

#if CONFIG_WIFI_ENABLED
// Set when WiFi could not be brought up (init failed, or AP fallback failed).
// The display task uses it to report the problem after boot.
static bool s_wifi_failed = false;

/**
 * @brief Initialize WiFi based on configuration
 *
 * Each phase is shown as a boot step. Failures are flagged in s_wifi_failed
 * instead of aborting the boot.
 */
static void init_wifi(void)
{
    esp_err_t ret;

    int step;

    // Initialize WiFi manager (the "WiFi" step is only listed on failure)
    ret = wifi_manager_init(NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize WiFi manager: %s", esp_err_to_name(ret));
        step = boot_status_begin("WiFi", NULL);
        boot_status_end(step, BOOT_STEP_ERROR, NULL);
        s_wifi_failed = true;
        return;
    }

    // Check if we have saved WiFi credentials
    const char *ssid = config_get_wifi_ssid();
    const char *password = config_get_wifi_password();
    bool ap_mode = config_get_wifi_ap_mode();

    if (!ap_mode && strlen(ssid) > 0) {
        // Try to connect to saved network
        ESP_LOGI(TAG, "Connecting to saved network: %s", ssid);
        step = boot_status_begin("WiFi STA", ssid);
        ret = wifi_manager_connect(ssid, password);

        if (ret == ESP_OK) {
            boot_status_end(step, BOOT_STEP_OK, NULL);
            // 2 rising tones on WiFi connection
            buzzer_tone(2200, 80);
            vTaskDelay(pdMS_TO_TICKS(60));
            buzzer_tone(3000, 100);
        } else {
            ESP_LOGW(TAG, "Failed to connect, starting AP mode");
            boot_status_end(step, BOOT_STEP_ERROR, NULL);
            ap_mode = true;
        }
    } else {
        ap_mode = true;
    }

    if (ap_mode) {
        // Start AP mode for configuration
        const char *ap_ssid = config_get_ap_ssid();
        const char *ap_pass = config_get_ap_password();
        ESP_LOGI(TAG, "Starting AP mode: %s", ap_ssid);
        step = boot_status_begin("WiFi AP", ap_ssid);
        ret = wifi_manager_start_ap(ap_ssid, ap_pass);
        if (ret == ESP_OK) {
            boot_status_end(step, BOOT_STEP_OK, NULL);
        } else {
            ESP_LOGE(TAG, "Failed to start AP mode: %s", esp_err_to_name(ret));
            boot_status_end(step, BOOT_STEP_ERROR, NULL);
            s_wifi_failed = true;
        }
    }
}
#endif

#if CONFIG_OLED_ENABLED
/** @brief Short WiFi status for the sensor screen (empty when WiFi is not built in) */
static void format_wifi_status(char *out, size_t n)
{
#if CONFIG_WIFI_ENABLED
    wifi_status_t st = wifi_manager_get_status();
    if (s_wifi_failed || st == WIFI_STATUS_ERROR) {
        snprintf(out, n, "WiFi:FALHA");
    } else if (st == WIFI_STATUS_CONNECTED) {
        snprintf(out, n, "WiFi:STA");
    } else if (st == WIFI_STATUS_AP_MODE) {
        snprintf(out, n, "WiFi:AP");
    } else {
        snprintf(out, n, "WiFi:...");
    }
#else
    out[0] = '\0';
#endif
}

/** @brief Short LoRaWAN link status for the sensor screen */
static void format_lora_status(char *out, size_t n)
{
    uint8_t attempt = 0;
    switch (lorawan_get_link_state(&attempt)) {
        case LORAWAN_LINK_RADIO_ERROR:    snprintf(out, n, "LoRa:ERRO"); break;
        case LORAWAN_LINK_NO_CREDENTIALS: snprintf(out, n, "LoRa:semcred"); break;
        case LORAWAN_LINK_JOINING:        snprintf(out, n, "LoRa:join%u", (unsigned)attempt); break;
        case LORAWAN_LINK_JOINED:         snprintf(out, n, "LoRa:OK"); break;
        case LORAWAN_LINK_IDLE:
        default:                          snprintf(out, n, "LoRa:..."); break;
    }
}
#endif

/**
 * @brief Display update task - cycles OLED display pages
 */
#if CONFIG_OLED_ENABLED
static void display_task(void *param)
{
    ESP_LOGI(TAG, "Display task started");

    // The boot step list owns the screen until app_main finishes booting
    while (!boot_status_is_finished()) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    if (!oled_display_is_ready()) {
        ESP_LOGW(TAG, "OLED not available, display task exiting");
        vTaskDelete(NULL);
        return;
    }

    while (1) {
        if (alarm_manager_is_active()) {
            alarm_info_t info;
            if (alarm_manager_get_active_info(&info)) {
                oled_display_show_alarm(&info);
            }
        } else {
            oled_page_t page = oled_display_get_page();
            switch (page) {
                case OLED_PAGE_SENSORS: {
                    sensor_data_t data;
                    sensor_manager_get_data(&data);
                    float tc = data.thermocouple_valid ? data.thermocouple_temp : NAN;
                    float t  = data.temp_hum_valid ? data.temperature : NAN;
                    float h  = data.temp_hum_valid ? data.humidity : NAN;
                    char wifi_st[17], lora_st[17];
                    format_wifi_status(wifi_st, sizeof(wifi_st));
                    format_lora_status(lora_st, sizeof(lora_st));
                    oled_display_show_sensors(t, h, tc, wifi_st, lora_st);
                    break;
                }
                case OLED_PAGE_SYSTEM: {
                    char ip[16] = "N/A";
#if CONFIG_WIFI_ENABLED
                    wifi_manager_get_ip(ip);
#endif
                    uint32_t uptime_s  = xTaskGetTickCount() / configTICK_RATE_HZ;
                    lorawan_stats_t lora_stats;
                    lorawan_get_stats(&lora_stats);
                    oled_display_show_system(ip, uptime_s,
                                             lora_stats.joined, lora_stats.dev_addr,
                                             lora_stats.uplink_count, lora_stats.last_rssi,
                                             lora_stats.last_snr);
                    break;
                }
                default:
                    break;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}
#endif

// Platform alarm event (fPort 3) scheduling
#define EVENT_HEARTBEAT_TICKS  pdMS_TO_TICKS(15 * 60 * 1000)  // 15 min since last event sent
#define EVENT_HEARTBEAT_SLACK_TICKS pdMS_TO_TICKS(60 * 1000)   // piggyback heartbeat on a reading
#define EVENT_RETRY_TICKS      pdMS_TO_TICKS(30 * 1000)       // after no join / failed send
#define EVENT_COALESCE_TICKS   pdMS_TO_TICKS(1500)            // merge bursts into one event
#define UPLINK_MAX_DELAY_TICKS ((TickType_t)0x3FFFFFFF)       // keep signed tick math valid

/** Wrap-safe: true if 'now' is at or past 'deadline'. */
static inline bool tick_reached(TickType_t now, TickType_t deadline)
{
    return (int32_t)(now - deadline) >= 0;
}

/** Wrap-safe ticks remaining until 'deadline' (0 if already reached). */
static inline TickType_t ticks_until(TickType_t now, TickType_t deadline)
{
    return tick_reached(now, deadline) ? 0 : (TickType_t)(deadline - now);
}

/**
 * @brief Absolute tick of the next periodic reading uplink.
 *
 * With WiFi and a synced clock the uplink is aligned to the next wall-clock
 * boundary of the interval (e.g. hourly at :00:00); otherwise it is one
 * interval from now.
 */
static TickType_t next_periodic_deadline(void)
{
    uint32_t interval_s = config_get_uplink_interval();
    if (interval_s < 10) interval_s = 10;
    uint32_t delay_s = interval_s;

#if CONFIG_WIFI_ENABLED
    if (clock_sync_is_synced()) {
        time_t now = time(NULL);
        time_t next = ((now / (time_t)interval_s) + 1) * (time_t)interval_s;
        // next - now is always in (0, interval_s] by the floor-division formula
        delay_s = (uint32_t)(next - now);
    }
#endif

    uint64_t delay_ticks = (uint64_t)delay_s * configTICK_RATE_HZ;
    if (delay_ticks > UPLINK_MAX_DELAY_TICKS) delay_ticks = UPLINK_MAX_DELAY_TICKS;
    return xTaskGetTickCount() + (TickType_t)delay_ticks;
}

#if CONFIG_WIFI_ENABLED
/** Parse a dotted IPv4 string into 4 bytes. Returns false on malformed input. */
static bool parse_ipv4(const char *s, uint8_t out[4])
{
    for (int i = 0; i < 4; i++) {
        unsigned v = 0;
        int digits = 0;
        while (*s >= '0' && *s <= '9' && digits < 3) {
            v = v * 10 + (unsigned)(*s++ - '0');
            digits++;
        }
        if (digits == 0 || v > 255) return false;
        out[i] = (uint8_t)v;
        if (i < 3 && *s++ != '.') return false;
    }
    return *s == '\0';
}
#endif

/**
 * @brief Send the platform alarm event (fPort 3) with a snapshot of the final state.
 *
 * Takes the pending signal, builds the 10-byte event and sends it unconfirmed.
 * ESP_OK commits the sent button count / error code; any failure requeues.
 */
static esp_err_t send_alarm_event(void)
{
    alarm_sync_event_t ev = {0};
    alarm_events_take(&ev.button, &ev.error);

    ev.version      = config_get_alarm_limits_version();
    ev.origin_local = config_get_alarm_limits_origin_local();
    ev.state[0]     = alarm_manager_get_channel_state(0);
    ev.state[1]     = alarm_manager_get_channel_state(1);
#if CONFIG_THERMOCOUPLE_ENABLED
    ev.state[2]     = alarm_manager_get_channel_state(2);
#else
    ev.state[2]     = 0;
#endif

#if CONFIG_WIFI_ENABLED
    if (wifi_manager_is_connected()) {
        char ip_str[16] = {0};
        if (wifi_manager_get_ip(ip_str) != ESP_OK || !parse_ipv4(ip_str, ev.ip)) {
            memset(ev.ip, 0, sizeof(ev.ip));
        }
    }
#endif

    uint8_t buf[ALARM_SYNC_EVENT_LEN];
    alarm_sync_build_event(&ev, buf);
    esp_err_t ret = lorawan_send(buf, ALARM_SYNC_EVENT_LEN, ALARM_SYNC_FPORT_EVENT, false);

    if (ret == ESP_OK) {
        alarm_events_commit(ev.button, ev.error);
    } else {
        alarm_events_requeue();
    }

    ESP_LOGI(TAG, "Alarm event fPort %d: %s (v=%u st=%u/%u/%u btn=%u err=%u) stack free min %u B",
             ALARM_SYNC_FPORT_EVENT, ret == ESP_OK ? "sent" : "FAILED",
             (unsigned)ev.version, ev.state[0], ev.state[1], ev.state[2],
             ev.button, ev.error, (unsigned)uxTaskGetStackHighWaterMark(NULL));
    return ret;
}

/** Build the CayenneLPP reading and send it on the configured fPort. */
static void send_reading(void)
{
    sensor_data_t data;
    sensor_manager_get_data(&data);

    cayenne_lpp_t lpp;
    cayenne_lpp_reset(&lpp);

    if (data.temp_hum_valid) {
        cayenne_lpp_add_temperature(&lpp, 1, data.temperature);
        cayenne_lpp_add_humidity(&lpp, 2, data.humidity);
    }

    if (data.thermocouple_valid) {
        cayenne_lpp_add_temperature(&lpp, 4, data.thermocouple_temp);
    }

    size_t payload_size = cayenne_lpp_get_size(&lpp);
    if (payload_size > 0) {
        uint8_t port = config_get_lorawan_port();
        lorawan_send(cayenne_lpp_get_buffer(&lpp), payload_size, port, false);
    }
}

/**
 * @brief Uplink task - periodic CayenneLPP readings and fPort 3 alarm events
 *
 * Schedule (all deadlines are absolute ticks, compared wrap-safe):
 *  - periodic deadline: send the reading, then the event if the heartbeat is
 *    due within 60 s (>= 14 min since the last event sent) or an event is
 *    pending;
 *  - heartbeat deadline (last event sent + 15 min): send the event alone;
 *  - event signal: wait ~1.5 s to coalesce, send the event, then keep waiting
 *    for the same periodic deadline (readings are never advanced).
 * Not joined or a failed event send: sleep a 30 s retry delay (bounded by the
 * periodic deadline) instead of waiting on the still-set pending bit.
 */
static void uplink_task(void *param)
{
    ESP_LOGI(TAG, "Uplink task started");

    // Wait for LoRaWAN to join
    while (!lorawan_is_joined()) {
        vTaskDelay(pdMS_TO_TICKS(5000));
    }

    ESP_LOGI(TAG, "LoRaWAN joined, starting uplinks");

    TickType_t periodic_deadline = next_periodic_deadline();
    TickType_t last_event_tick = 0;
    bool event_ever_sent = false;   // false => heartbeat due (first event right after join)
    bool retry_hold = false;        // sleep before waiting on the pending bit again

    while (1) {
        TickType_t now = xTaskGetTickCount();
        bool joined = lorawan_is_joined();
        bool heartbeat_due = !event_ever_sent ||
                             tick_reached(now, last_event_tick + EVENT_HEARTBEAT_TICKS);

        // 1. Periodic reading (+ event if heartbeat due or pending)
        if (tick_reached(now, periodic_deadline)) {
            if (joined) {
                send_reading();
                // Heartbeat due within the slack rides on this reading instead
                // of going out as a separate uplink seconds later.
                bool hb_soon = !event_ever_sent ||
                               tick_reached(now + EVENT_HEARTBEAT_SLACK_TICKS,
                                            last_event_tick + EVENT_HEARTBEAT_TICKS);
                if (hb_soon || alarm_events_wait(0)) {
                    if (send_alarm_event() == ESP_OK) {
                        last_event_tick = xTaskGetTickCount();
                        event_ever_sent = true;
                    } else {
                        retry_hold = true;
                    }
                }
            }
            // Not joined: nothing sent, nothing cleared. Recompute after the
            // sends (as before) so a backward clock step cannot fire a
            // second reading right after the boundary.
            periodic_deadline = next_periodic_deadline();
            continue;
        }

        TickType_t to_periodic = ticks_until(now, periodic_deadline);

        // 2. Not joined, or a send just failed: bounded sleep, no busy loop
        if (!joined || retry_hold) {
            if (!joined) {
                // Force an event right after rejoin; also avoids the signed
                // heartbeat comparison wrapping after a > 24.8-day outage.
                event_ever_sent = false;
            }
            retry_hold = false;
            vTaskDelay(to_periodic < EVENT_RETRY_TICKS ? to_periodic : EVENT_RETRY_TICKS);
            continue;
        }

        // 3. Heartbeat with no periodic reading due
        if (heartbeat_due) {
            if (send_alarm_event() == ESP_OK) {
                last_event_tick = xTaskGetTickCount();
                event_ever_sent = true;
            } else {
                retry_hold = true;
            }
            continue;
        }

        // 4. Wait for an event until the nearest deadline (always finite)
        TickType_t to_heartbeat = ticks_until(now, last_event_tick + EVENT_HEARTBEAT_TICKS);
        TickType_t timeout = to_periodic < to_heartbeat ? to_periodic : to_heartbeat;
        if (!alarm_events_wait(timeout)) {
            continue;   // a deadline was reached; handled on the next pass
        }

        if (!lorawan_is_joined()) {
            retry_hold = true;   // pending bit untouched; sent after join
            continue;
        }

        vTaskDelay(EVENT_COALESCE_TICKS);
        if (send_alarm_event() == ESP_OK) {
            last_event_tick = xTaskGetTickCount();
            event_ever_sent = true;
        } else {
            retry_hold = true;
        }
    }
}

void app_main(void)
{
    // Initialize log buffer FIRST to capture all logs
    log_buffer_init();

    // Install GPIO ISR service once here; all drivers (LoRa, button) reuse it
    gpio_install_isr_service(ESP_INTR_FLAG_IRAM);

    // Set log level to WARN (suppress INFO and DEBUG messages)
    esp_log_level_set("*", ESP_LOG_WARN);

    // Allow important startup messages
    esp_log_level_set("MAIN", ESP_LOG_INFO);
    esp_log_level_set("BOOT", ESP_LOG_INFO);
    esp_log_level_set("LORAWAN", ESP_LOG_INFO);
    esp_log_level_set("alarm_sync", ESP_LOG_INFO);
    esp_log_level_set("SENSOR_MGR", ESP_LOG_INFO);
    esp_log_level_set("MAX6675", ESP_LOG_INFO);
    esp_log_level_set("FWREP", ESP_LOG_INFO);
#if CONFIG_OLED_ENABLED
    esp_log_level_set("OLED", ESP_LOG_INFO);
#endif
#if CONFIG_WIFI_ENABLED
    esp_log_level_set("CLOCK_SYNC", ESP_LOG_INFO);
    esp_log_level_set("AUTO_UPD", ESP_LOG_INFO);
#endif

    ESP_LOGI(TAG, "==========================================");
    ESP_LOGI(TAG, "  LoRaWAN End Device - Sensor Node");
    ESP_LOGI(TAG, "==========================================");

    // Initialize buzzer hardware (no sound yet)
    buzzer_init();
    boot_status_init();

    int step;

#if CONFIG_OLED_ENABLED
    // Bring up the I2C bus and OLED first so every later step is visible
    step = boot_status_begin("Display", NULL);
    esp_err_t disp_ret = sensor_manager_bus_init();
    if (disp_ret == ESP_OK) {
        disp_ret = oled_display_init(sensor_manager_get_i2c_bus());
    }
    boot_status_end(step, disp_ret == ESP_OK ? BOOT_STEP_OK : BOOT_STEP_ERROR, NULL);
#endif

    // Initialize configuration manager (includes LittleFS). On failure the
    // in-memory defaults loaded by config_init() are used and boot continues.
    ESP_LOGI(TAG, "Initializing configuration...");
    step = boot_status_begin("Config", NULL);
    bool config_ok = (config_init() == ESP_OK);
    if (config_ok) {
        boot_status_end(step, BOOT_STEP_OK, NULL);
    } else {
        ESP_LOGE(TAG, "Failed to initialize configuration, using defaults");
        boot_status_end(step, BOOT_STEP_ERROR, "usando padroes");
    }

    // Detect sensors and take a first reading
    step = boot_status_begin("Sensor", NULL);
    if (sensor_manager_init() == ESP_OK) {
        sensor_manager_read();
        sensor_data_t data;
        sensor_manager_get_data(&data);
        char detail[24];
        const char *sname = strcmp(data.sensor_name, "None") == 0 ? "nenhum" : data.sensor_name;
        snprintf(detail, sizeof(detail), "%s%s", sname,
                 data.thermocouple_valid ? " +TC" : "");
        boot_status_end(step, BOOT_STEP_OK, detail);
    } else {
        ESP_LOGE(TAG, "Failed to initialize sensor manager");
        boot_status_end(step, BOOT_STEP_ERROR, NULL);
    }

#if CONFIG_WIFI_ENABLED
    // Boot decision: enter factory setup mode when unprovisioned or the
    // button (GPIO25) is held at boot. This MUST run before WiFi/web-server/
    // LoRaWAN init so the radio is clean for ESP-NOW factory provisioning.
    // Skipped when config failed to load: the provisioned flag is unknown.
    {
        gpio_config_t btn_cfg = {
            .pin_bit_mask = (1ULL << BUTTON_GPIO),
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        gpio_config(&btn_cfg);
        bool button_held = (gpio_get_level(BUTTON_GPIO) == 0);
        bool provisioned = config_get_factory_provisioned();

        if (config_ok && (!provisioned || button_held)) {
            ESP_LOGW(TAG, "Entering FACTORY SETUP mode (prov=%d btn=%d)",
                     provisioned, button_held);
            step = boot_status_begin("Modo SETUP", NULL);
            boot_status_end(step, BOOT_STEP_OK,
                            button_held ? "botao" : "nao provisionado");

            espnow_setup_run();  // never returns
        }
    }
#endif

    // Apply buzzer volume from config, then play startup melody
    buzzer_set_volume(config_get_buzzer_volume());
    buzzer_tone(1800, 80);
    vTaskDelay(pdMS_TO_TICKS(60));
    buzzer_tone(2400, 80);
    vTaskDelay(pdMS_TO_TICKS(60));
    buzzer_tone(3200, 100);

    // Initialize status LED
    if (status_led_init() != ESP_OK) {
        ESP_LOGW(TAG, "Failed to initialize status LED");
    }

#if CONFIG_WIFI_ENABLED
    // Initialize WiFi (failures are shown as boot steps, boot continues)
    ESP_LOGI(TAG, "Initializing WiFi...");
    init_wifi();

    if (!s_wifi_failed) {
        // Wait for WiFi to be ready
        vTaskDelay(pdMS_TO_TICKS(1000));

        // Start web server
        ESP_LOGI(TAG, "Starting web server...");
        step = boot_status_begin("Web", NULL);
        web_server_config_t web_cfg = {
            .port = 80,
            .username = config_get_web_username(),
            .password = config_get_web_password(),
            .auth_enabled = config_get_web_auth_enabled(),
        };

        if (web_server_init(&web_cfg) != ESP_OK) {
            ESP_LOGE(TAG, "Failed to start web server!");
            boot_status_end(step, BOOT_STEP_ERROR, NULL);
        } else {
            char ip[16] = "";
            if (wifi_manager_get_ip(ip) == ESP_OK) {
                ESP_LOGI(TAG, "==========================================");
                ESP_LOGI(TAG, "  Web Interface: http://%s", ip);
                ESP_LOGI(TAG, "==========================================");
            }
            boot_status_end(step, BOOT_STEP_OK, ip);
        }
    }
#endif

    // Initialize health monitor (starts monitoring task)
    ESP_LOGI(TAG, "Starting health monitor...");
    if (health_monitor_init() != ESP_OK) {
        ESP_LOGW(TAG, "Failed to start health monitor");
    }

#if CONFIG_WIFI_ENABLED
    // Initialize clock sync module
    clock_sync_init();
#endif

    // Event signaling for platform uplinks (starts pending: first event after join)
    alarm_events_init();

    // Initialize alarm manager
    if (alarm_manager_init() != ESP_OK) {
        ESP_LOGW(TAG, "Failed to initialize alarm manager");
    }

    // Initialize button handler (GPIO25)
    if (button_handler_init() != ESP_OK) {
        ESP_LOGW(TAG, "Failed to initialize button handler");
    }

    // Spawn FreeRTOS tasks
    ESP_LOGI(TAG, "Starting FreeRTOS tasks...");
    step = boot_status_begin("Tasks", NULL);

    // Sensor task - Core 0, Priority 5, Stack 4096
    xTaskCreatePinnedToCore(sensor_task, "sensor", 6144, NULL, 5, NULL, 0);

    // LoRaWAN task - Core 1, Priority 6, Stack 8192
    xTaskCreatePinnedToCore(lorawan_task, "lorawan", 8192, NULL, 6, NULL, 1);

    // Uplink task - Core 0, Priority 4, Stack 4096
    xTaskCreatePinnedToCore(uplink_task, "uplink", 4096, NULL, 4, NULL, 0);

    // Alarm limits sync task (fPort 11 downlinks) - Core 0, Priority 3, Stack 4096
    alarm_sync_task_start();

    // Firmware report task (fPort 4) - Core 0, Priority 3, Stack 4096
    fw_report_init();
    xTaskCreatePinnedToCore(fw_report_task, "fw_report", 4096, NULL, 3, NULL, 0);

#if CONFIG_OLED_ENABLED
    // Display task - Core 0, Priority 3, Stack 4096
    xTaskCreatePinnedToCore(display_task, "display", 4096, NULL, 3, NULL, 0);
#endif

#if CONFIG_WIFI_ENABLED
    // Clock sync task - Core 0, Priority 3, Stack 4096
    xTaskCreatePinnedToCore(clock_sync_task, "clock_sync", 4096, NULL, 3, NULL, 0);

    // Auto-updater task - Core 0, Priority 3, Stack 8KB
    if (auto_updater_init() != ESP_OK) {
        ESP_LOGW(TAG, "Failed to start auto-updater");
    }
#endif

#if CONFIG_FUOTA_ENABLED
    if (fuota_init() == ESP_OK) {
        xTaskCreatePinnedToCore(fuota_task, "fuota", 8192, NULL, 4, NULL, 0);
    } else {
        ESP_LOGW(TAG, "FUOTA init failed");
    }
#endif

    boot_status_end(step, BOOT_STEP_OK, NULL);

    // Keep the final step list on screen briefly, then hand the OLED over
    // to the display task
    vTaskDelay(pdMS_TO_TICKS(1000));
    boot_status_finish();

    ESP_LOGI(TAG, "System ready!");
}
