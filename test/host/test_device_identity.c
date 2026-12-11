#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "device_identity.h"

static const uint8_t MAC[6] = {0x34, 0x98, 0x7A, 0x91, 0xEA, 0x70};

static void test_eui64(void)
{
    char eui[IDENTITY_EUI_STR_LEN];
    identity_eui64_from_mac(MAC, eui);
    assert(strcmp(eui, "34987afffe91ea70") == 0);
}

static void test_mac_str(void)
{
    char s[IDENTITY_MAC_STR_LEN];
    identity_mac_to_str(MAC, s);
    assert(strcmp(s, "34:98:7A:91:EA:70") == 0);
}

static void test_default_name(void)
{
    char n[32];
    identity_default_name(MAC, n, sizeof n);
    assert(strcmp(n, "sensor-91ea70") == 0);

    char pequeno[8];
    identity_default_name(MAC, pequeno, sizeof pequeno);   /* trunca sem estourar */
    assert(strlen(pequeno) == sizeof pequeno - 1);
}

static void test_normalize_ok(void)
{
    char out[IDENTITY_EUI_STR_LEN];
    assert(identity_normalize_hex("A1B2C3D4E5F60708", 16, out, sizeof out));
    assert(strcmp(out, "a1b2c3d4e5f60708") == 0);
    assert(identity_normalize_hex("A1:B2:C3:D4:E5:F6:07:08", 16, out, sizeof out));
    assert(strcmp(out, "a1b2c3d4e5f60708") == 0);
    assert(identity_normalize_hex("a1-b2-c3-d4 e5-f6-07-08", 16, out, sizeof out));
    assert(strcmp(out, "a1b2c3d4e5f60708") == 0);

    char key[33];
    assert(identity_normalize_hex("00112233445566778899AABBCCDDEEFF", 32, key, sizeof key));
    assert(strcmp(key, "00112233445566778899aabbccddeeff") == 0);
}

static void test_normalize_falha(void)
{
    char out[IDENTITY_EUI_STR_LEN];
    assert(!identity_normalize_hex("a1b2c3d4e5f6070", 16, out, sizeof out));    /* 15 */
    assert(out[0] == '\0');
    assert(!identity_normalize_hex("a1b2c3d4e5f607080", 16, out, sizeof out));  /* 17 */
    assert(!identity_normalize_hex("g1b2c3d4e5f60708", 16, out, sizeof out));   /* não hex */
    assert(!identity_normalize_hex("", 16, out, sizeof out));
    assert(!identity_normalize_hex(NULL, 16, out, sizeof out));
    char curto[8];
    assert(!identity_normalize_hex("a1b2c3d4e5f60708", 16, curto, sizeof curto)); /* buffer */
}

int main(void)
{
    test_eui64();
    test_mac_str();
    test_default_name();
    test_normalize_ok();
    test_normalize_falha();
    printf("OK test_device_identity\n");
    return 0;
}
