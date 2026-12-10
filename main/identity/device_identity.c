#include "device_identity.h"

#include <ctype.h>
#include <stdio.h>

void identity_eui64_from_mac(const uint8_t m[6], char out[IDENTITY_EUI_STR_LEN])
{
    snprintf(out, IDENTITY_EUI_STR_LEN, "%02x%02x%02xfffe%02x%02x%02x",
             m[0], m[1], m[2], m[3], m[4], m[5]);
}

void identity_mac_to_str(const uint8_t m[6], char out[IDENTITY_MAC_STR_LEN])
{
    snprintf(out, IDENTITY_MAC_STR_LEN, "%02X:%02X:%02X:%02X:%02X:%02X",
             m[0], m[1], m[2], m[3], m[4], m[5]);
}

void identity_default_name(const uint8_t m[6], char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    snprintf(out, out_len, "sensor-%02x%02x%02x", m[3], m[4], m[5]);
}

bool identity_normalize_hex(const char *in, size_t n_digits, char *out, size_t out_len)
{
    if (!out || out_len < n_digits + 1) {
        if (out && out_len) out[0] = '\0';
        return false;
    }
    out[0] = '\0';
    if (!in) return false;

    size_t k = 0;
    for (const char *p = in; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == ':' || c == '-' || c == ' ') continue;
        if (!isxdigit(c) || k >= n_digits) {
            out[0] = '\0';
            return false;
        }
        out[k++] = (char)tolower(c);
    }
    if (k != n_digits) {
        out[0] = '\0';
        return false;
    }
    out[k] = '\0';
    return true;
}
