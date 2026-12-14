#pragma once
/**
 * @file device_identity.h
 * @brief Identidade estável da placa a partir do MAC (lógica pura, testada no host).
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define IDENTITY_EUI_STR_LEN 17   /* 16 hex + '\0' */
#define IDENTITY_MAC_STR_LEN 18   /* "AA:BB:CC:DD:EE:FF" + '\0' */

/** EUI-64 a partir do MAC-48: insere FFFE no meio, em hex minúsculo. */
void identity_eui64_from_mac(const uint8_t mac[6], char out[IDENTITY_EUI_STR_LEN]);

/** MAC no formato do ANNOUNCE do ESP-NOW: "AA:BB:CC:DD:EE:FF" (maiúsculas). */
void identity_mac_to_str(const uint8_t mac[6], char out[IDENTITY_MAC_STR_LEN]);

/** Nome padrão "sensor-xxyyzz" com os 3 últimos bytes do MAC. Trunca se out_len for curto. */
void identity_default_name(const uint8_t mac[6], char *out, size_t out_len);

/**
 * Normaliza hex: ignora ':', '-' e ' ', exige exatamente n_digits dígitos
 * hexadecimais e devolve em minúsculas. Em falha, out fica "" e retorna false.
 */
bool identity_normalize_hex(const char *in, size_t n_digits, char *out, size_t out_len);
