/**
 * @file fw_contract.c
 * @brief LFU1 header reader and fPort 4 report builder (pure C)
 */
#include "fw_contract.h"

#include <string.h>

bool fw_report_encode(uint8_t reason, uint8_t result, uint8_t variant,
                      const uint8_t digest[FW_DIGEST_LEN],
                      uint8_t out[FW_REPORT_LEN])
{
    if (!digest || !out) {
        return false;
    }
    if (reason < FW_REASON_BOOT || reason > FW_REASON_FUOTA_FAILED) {
        return false;
    }
    if (result > FW_RESULT_INCOMPLETE) {
        return false;
    }
    if (variant < FW_VARIANT_4MB_STANDARD || variant > FW_VARIANT_2MB_HEADLESS) {
        return false;
    }
    out[0] = FW_REPORT_VERSION;
    out[1] = reason;
    out[2] = result;
    out[3] = variant;
    memcpy(&out[4], digest, FW_DIGEST8_LEN);
    return true;
}

uint8_t fw_variant_select(unsigned flash_mb, bool thermocouple, bool wifi, bool oled)
{
    if (flash_mb == 4 && wifi && oled) {
        return thermocouple ? FW_VARIANT_4MB_THERMOCOUPLE : FW_VARIANT_4MB_STANDARD;
    }
    if (flash_mb == 2 && !thermocouple) {
        if (wifi && oled) {
            return FW_VARIANT_2MB_STANDARD;
        }
        if (!wifi && !oled) {
            return FW_VARIANT_2MB_HEADLESS;
        }
    }
    return 0;
}

bool fw_port_is_reserved(uint8_t port)
{
    switch (port) {
    case 3:    /* alarm events */
    case 4:    /* firmware report */
    case 10:   /* configuration */
    case 11:   /* alarm limits */
    case 200:  /* TS005 */
    case 201:  /* TS004 */
    case 202:  /* TS003 */
        return true;
    default:
        return false;
    }
}

lfu1_status_t lfu1_parse_header(const uint8_t head[LFU1_HEADER_LEN], size_t package_len,
                                uint32_t slot_size, lfu1_header_t *out)
{
    static const uint8_t magic[4] = { 'L', 'F', 'U', '1' };

    if (!head || !out) {
        return LFU1_ERR_ARG;
    }
    if (package_len <= LFU1_HEADER_LEN || package_len > LFU1_MAX_PACKAGE) {
        return LFU1_ERR_LENGTH;
    }
    if (memcmp(head, magic, sizeof(magic)) != 0) {
        return LFU1_ERR_MAGIC;
    }
    if (head[4] != LFU1_TYPE_PATCH) {
        return LFU1_ERR_TYPE;
    }
    if (head[5] != 0 || head[6] != 0 || head[7] != 0) {
        return LFU1_ERR_RESERVED;
    }
    uint32_t target_size = (uint32_t)head[8] | ((uint32_t)head[9] << 8) |
                           ((uint32_t)head[10] << 16) | ((uint32_t)head[11] << 24);
    if (target_size == 0 || target_size > slot_size) {
        return LFU1_ERR_TARGET_SIZE;
    }
    out->target_size = target_size;
    memcpy(out->base_digest, &head[12], FW_DIGEST_LEN);
    memcpy(out->target_digest, &head[44], FW_DIGEST_LEN);
    return LFU1_OK;
}
