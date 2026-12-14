/**
 * @file fw_report.h
 * @brief Firmware report on fPort 4: which image this board is running.
 *
 * Every variant sends it (spec 6.5). The platform marks a board as updated
 * only from this report, never from the network server status.
 */
#ifndef FW_REPORT_H
#define FW_REPORT_H

#include <stdint.h>
#include "esp_err.h"
#include "fw_contract.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Pick the variant code and load the last FUOTA result from NVS.
 * Call once, before creating fw_report_task and after NVS is up.
 */
esp_err_t fw_report_init(void);

/**
 * @brief Task: reads the digest of the running image, then sends reason 1
 * after the join and reason 2 every 24 h. Stack: 4096.
 */
void fw_report_task(void *param);

/**
 * @brief Record the outcome of a FUOTA attempt and report it (3 frames,
 * 1 min apart). The result is stored in NVS and repeated in every later
 * report until the next attempt.
 *
 * @param reason FW_REASON_FUOTA_APPLIED or FW_REASON_FUOTA_FAILED
 */
void fw_report_notify(fw_report_reason_t reason, fw_result_t result);

/**
 * @brief SHA-256 of the running image (FW_DIGEST_LEN bytes), or NULL until
 * fw_report_task has read it.
 */
const uint8_t *fw_report_running_digest(void);

/** @brief fw_variant_t of this build, or 0 if it is not one of the 4 SKUs. */
uint8_t fw_report_variant(void);

#ifdef __cplusplus
}
#endif

#endif /* FW_REPORT_H */
