/**
 * @file fw_contract.h
 * @brief FUOTA contract shared with the platform: LFU1 package header and
 *        the 12-byte firmware report sent on fPort 4.
 *
 * Pure C (libc only): compiled into the firmware and into the host tests.
 * The same bytes are checked on the platform side (apps/fuota/contrato.py)
 * against test/host/vetores_contrato.json.
 */
#ifndef FW_CONTRACT_H
#define FW_CONTRACT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Firmware report (uplink, fPort 4, 12 bytes) ---- */

#define FW_REPORT_FPORT    4
#define FW_REPORT_LEN      12
#define FW_REPORT_VERSION  1
#define FW_DIGEST_LEN      32
#define FW_DIGEST8_LEN     8

typedef enum {
    FW_REASON_BOOT          = 1,  /* boot / join */
    FW_REASON_PERIODIC      = 2,  /* every 24 h */
    FW_REASON_FUOTA_APPLIED = 3,
    FW_REASON_FUOTA_FAILED  = 4,
} fw_report_reason_t;

typedef enum {
    FW_RESULT_NONE         = 0,
    FW_RESULT_OK           = 1,
    FW_RESULT_WRONG_BASE   = 2,
    FW_RESULT_BAD_MIC      = 3,
    FW_RESULT_PATCH_FAILED = 4,
    FW_RESULT_BAD_IMAGE    = 5,
    FW_RESULT_ROLLBACK     = 6,
    FW_RESULT_INCOMPLETE   = 7,
} fw_result_t;

typedef enum {
    FW_VARIANT_4MB_STANDARD     = 1,
    FW_VARIANT_4MB_THERMOCOUPLE = 2,
    FW_VARIANT_2MB_STANDARD     = 3,
    FW_VARIANT_2MB_HEADLESS     = 4,
} fw_variant_t;

/**
 * @brief Build the 12-byte firmware report.
 *
 * @param reason  1..4 (fw_report_reason_t)
 * @param result  0..7 (fw_result_t)
 * @param variant 1..4 (fw_variant_t)
 * @param digest  SHA-256 of the running image (32 bytes); only the first 8 are sent
 * @param out     receives FW_REPORT_LEN bytes
 * @return false (out untouched) if a code is out of range or a pointer is NULL
 */
bool fw_report_encode(uint8_t reason, uint8_t result, uint8_t variant,
                      const uint8_t digest[FW_DIGEST_LEN],
                      uint8_t out[FW_REPORT_LEN]);

/**
 * @brief Variant code of a build, from its build options.
 *
 * @param flash_mb flash size of the build, in MB
 * @return fw_variant_t, or 0 when the options match none of the 4 SKUs of
 *         build.sh (such a build sends no report)
 */
uint8_t fw_variant_select(unsigned flash_mb, bool thermocouple, bool wifi, bool oled);

/**
 * @brief true for the fPorts the contract reserves (3, 4, 10, 11, 200, 201,
 *        202): the sensor reading must never be sent on one of them.
 */
bool fw_port_is_reserved(uint8_t port);

/* ---- FUOTA package v1 ("LFU1") ---- */

#define LFU1_HEADER_LEN   76
#define LFU1_MAX_PACKAGE  262144u   /* whole package, header included */
#define LFU1_TYPE_PATCH   0x01

typedef struct {
    uint32_t target_size;                  /* size of the target image, bytes */
    uint8_t  base_digest[FW_DIGEST_LEN];   /* image the patch applies to */
    uint8_t  target_digest[FW_DIGEST_LEN]; /* image the patch produces */
} lfu1_header_t;

typedef enum {
    LFU1_OK = 0,
    LFU1_ERR_ARG,          /* NULL pointer */
    LFU1_ERR_LENGTH,       /* shorter than the header + 1 byte of patch, or above LFU1_MAX_PACKAGE */
    LFU1_ERR_MAGIC,
    LFU1_ERR_TYPE,         /* anything but LFU1_TYPE_PATCH */
    LFU1_ERR_RESERVED,     /* bytes 5..7 must be zero */
    LFU1_ERR_TARGET_SIZE,  /* zero or larger than the OTA slot */
} lfu1_status_t;

/**
 * @brief Validate and read the LFU1 header.
 *
 * @param head        first LFU1_HEADER_LEN bytes of the package
 * @param package_len length of the whole package (header + patch)
 * @param slot_size   size of the inactive OTA partition, bytes
 * @param out         filled only when LFU1_OK is returned
 *
 * Every error maps to report result FW_RESULT_PATCH_FAILED (spec 6.5).
 */
lfu1_status_t lfu1_parse_header(const uint8_t head[LFU1_HEADER_LEN], size_t package_len,
                                uint32_t slot_size, lfu1_header_t *out);

#ifdef __cplusplus
}
#endif

#endif /* FW_CONTRACT_H */
