/**
 * @file fw_report.c
 * @brief Firmware report on fPort 4 (digest of the running image, variant,
 *        last FUOTA result)
 */
#include "fw_report.h"

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "nvs.h"
#include "sdkconfig.h"
#include "fw_sched.h"
#include "lorawan_handler.h"

static const char *TAG = "FWREP";

#define FWREP_NVS_NAMESPACE "fwrep"
#define FWREP_NVS_KEY       "last_res"
#define FWREP_POLL_MS       5000

#if CONFIG_ESPTOOLPY_FLASHSIZE_4MB
#define FWREP_FLASH_MB 4
#elif CONFIG_ESPTOOLPY_FLASHSIZE_2MB
#define FWREP_FLASH_MB 2
#else
#define FWREP_FLASH_MB 0
#endif

#if CONFIG_THERMOCOUPLE_ENABLED
#define FWREP_THERMOCOUPLE true
#else
#define FWREP_THERMOCOUPLE false
#endif

#if CONFIG_WIFI_ENABLED
#define FWREP_WIFI true
#else
#define FWREP_WIFI false
#endif

#if CONFIG_OLED_ENABLED
#define FWREP_OLED true
#else
#define FWREP_OLED false
#endif

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;  /* guards s_sched and s_last_result */
static fw_sched_t s_sched;
static uint8_t s_last_result = FW_RESULT_NONE;
static uint8_t s_variant;
static uint8_t s_digest[FW_DIGEST_LEN];
static volatile bool s_digest_ready;

static int64_t now_s(void)
{
    return esp_timer_get_time() / 1000000;
}

static void digest8_hex(char out[2 * FW_DIGEST8_LEN + 1])
{
    for (int i = 0; i < FW_DIGEST8_LEN; i++) {
        snprintf(&out[2 * i], 3, "%02x", s_digest[i]);
    }
}

esp_err_t fw_report_init(void)
{
    s_variant = fw_variant_select(FWREP_FLASH_MB, FWREP_THERMOCOUPLE, FWREP_WIFI, FWREP_OLED);

    /* No NVS (headless build) or no key yet: the result is "none". */
    uint8_t stored = FW_RESULT_NONE;
    nvs_handle_t h;
    if (nvs_open(FWREP_NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, FWREP_NVS_KEY, &stored) != ESP_OK || stored > FW_RESULT_INCOMPLETE) {
            stored = FW_RESULT_NONE;
        }
        nvs_close(h);
    }
    s_last_result = stored;
    return ESP_OK;
}

uint8_t fw_report_variant(void)
{
    return s_variant;
}

const uint8_t *fw_report_running_digest(void)
{
    return s_digest_ready ? s_digest : NULL;
}

void fw_report_notify(fw_report_reason_t reason, fw_result_t result)
{
    if (reason != FW_REASON_FUOTA_APPLIED && reason != FW_REASON_FUOTA_FAILED) {
        return;
    }
    if ((unsigned)result > FW_RESULT_INCOMPLETE) {
        return;
    }

    nvs_handle_t h;
    esp_err_t err = nvs_open(FWREP_NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_u8(h, FWREP_NVS_KEY, (uint8_t)result);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Result %u not stored in NVS (%s)", (unsigned)result, esp_err_to_name(err));
    }

    portENTER_CRITICAL(&s_lock);
    s_last_result = (uint8_t)result;
    fw_sched_notify(&s_sched, (uint8_t)reason);
    portEXIT_CRITICAL(&s_lock);
}

void fw_report_task(void *param)
{
    (void)param;

    if (s_variant == 0) {
        ESP_LOGW(TAG, "Build options match no known SKU: no firmware report");
        vTaskDelete(NULL);
        return;
    }

    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_err_t err = running ? esp_partition_get_sha256(running, s_digest) : ESP_ERR_NOT_FOUND;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Digest of the running image not available (%s): no firmware report",
                 esp_err_to_name(err));
        vTaskDelete(NULL);
        return;
    }
    s_digest_ready = true;

    char hex[2 * FW_DIGEST8_LEN + 1];
    digest8_hex(hex);
    ESP_LOGI(TAG, "running digest8=%s variant=%u last_result=%u stack_free=%u",
             hex, (unsigned)s_variant, (unsigned)s_last_result,
             (unsigned)uxTaskGetStackHighWaterMark(NULL));

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(FWREP_POLL_MS));
        if (!lorawan_is_joined()) {
            continue;
        }

        int64_t t = now_s();
        portENTER_CRITICAL(&s_lock);
        uint8_t reason = fw_sched_next(&s_sched, t);
        uint8_t result = s_last_result;
        portEXIT_CRITICAL(&s_lock);
        if (reason == 0) {
            continue;
        }

        uint8_t payload[FW_REPORT_LEN];
        bool ok = fw_report_encode(reason, result, s_variant, s_digest, payload) &&
                  lorawan_send(payload, sizeof(payload), FW_REPORT_FPORT, false) == ESP_OK;

        t = now_s();
        portENTER_CRITICAL(&s_lock);
        fw_sched_done(&s_sched, reason, ok, t);
        portEXIT_CRITICAL(&s_lock);

        ESP_LOGI(TAG, "reason=%u result=%u variant=%u digest8=%s sent=%s",
                 (unsigned)reason, (unsigned)result, (unsigned)s_variant, hex, ok ? "ok" : "fail");
    }
}
