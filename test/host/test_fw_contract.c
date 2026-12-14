#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fw_contract.h"
#include "vetores_contrato.h"

#define SLOT_OTA 1703936u  /* ota_0 / ota_1 of the 4 MB boards */

/* Mirror of ler_relatorio() in apps/fuota/contrato.py (platform side). */
static bool plataforma_aceita(const uint8_t *p, size_t len)
{
    if (len != 12 || p[0] != 1) return false;
    if (p[1] < 1 || p[1] > 4) return false;
    if (p[2] > 7) return false;
    if (p[3] < 1 || p[3] > 4) return false;
    return true;
}

static void test_relatorio_bate_com_os_vetores(void)
{
    for (int i = 0; i < N_RELATORIOS; i++) {
        const vetor_relatorio_t *v = &RELATORIOS[i];
        uint8_t digest[FW_DIGEST_LEN];
        memset(digest, 0xEE, sizeof digest);          /* bytes 8..31 must not leak */
        memcpy(digest, v->digest8, 8);
        uint8_t out[FW_REPORT_LEN];
        memset(out, 0xAA, sizeof out);
        assert(fw_report_encode(v->motivo, v->resultado, v->variante, digest, out));
        assert(memcmp(out, v->payload, FW_REPORT_LEN) == 0);
        assert(plataforma_aceita(out, FW_REPORT_LEN));
    }
}

static void test_relatorio_recusa_codigo_fora_da_faixa(void)
{
    uint8_t digest[FW_DIGEST_LEN] = {0};
    uint8_t out[FW_REPORT_LEN];
    memset(out, 0xAA, sizeof out);
    assert(!fw_report_encode(0, 0, 1, digest, out));   /* motivo 0 */
    assert(!fw_report_encode(5, 0, 1, digest, out));   /* motivo 5 */
    assert(!fw_report_encode(1, 8, 1, digest, out));   /* resultado 8 */
    assert(!fw_report_encode(1, 0, 0, digest, out));   /* variante 0 */
    assert(!fw_report_encode(1, 0, 5, digest, out));   /* variante 5 */
    assert(!fw_report_encode(1, 0, 1, NULL, out));
    assert(!fw_report_encode(1, 0, 1, digest, NULL));
    for (size_t i = 0; i < sizeof out; i++) assert(out[i] == 0xAA);  /* untouched */
}

static void test_espelho_da_plataforma_recusa_os_invalidos(void)
{
    /* Guards the mirror above: it must reject what the platform rejects. */
    for (int i = 0; i < N_INVALIDOS; i++) {
        assert(!plataforma_aceita(INVALIDOS[i].payload, INVALIDOS[i].len));
    }
}

static void test_cabecalho_bate_com_os_vetores(void)
{
    for (int i = 0; i < N_CABECALHOS; i++) {
        const vetor_cabecalho_t *v = &CABECALHOS[i];
        lfu1_header_t h;
        memset(&h, 0, sizeof h);
        assert(lfu1_parse_header(v->cabecalho, LFU1_HEADER_LEN + 1, SLOT_OTA, &h) == LFU1_OK);
        assert(h.target_size == v->tamanho_alvo);
        assert(memcmp(h.base_digest, v->digest_base, 32) == 0);
        assert(memcmp(h.target_digest, v->digest_alvo, 32) == 0);
    }
}

static void test_cabecalho_do_pacote_real(void)
{
    /* V_PACOTE is the 1100-byte package ChirpStack 4.17 fragmented. */
    lfu1_header_t h;
    assert(sizeof(V_PACOTE) == 1100);
    assert(lfu1_parse_header(V_PACOTE, sizeof(V_PACOTE), SLOT_OTA, &h) == LFU1_OK);
    assert(memcmp(h.base_digest, V_DESCRIPTOR, 4) == 0);  /* descriptor = base digest[0:4] */
}

static void test_cabecalho_invalido(void)
{
    uint8_t c[LFU1_HEADER_LEN];
    lfu1_header_t h;
    const size_t len = LFU1_HEADER_LEN + 100;

    memcpy(c, CABECALHOS[0].cabecalho, sizeof c);
    assert(lfu1_parse_header(c, len, SLOT_OTA, &h) == LFU1_OK);

    assert(lfu1_parse_header(NULL, len, SLOT_OTA, &h) == LFU1_ERR_ARG);
    assert(lfu1_parse_header(c, len, SLOT_OTA, NULL) == LFU1_ERR_ARG);

    assert(lfu1_parse_header(c, LFU1_HEADER_LEN, SLOT_OTA, &h) == LFU1_ERR_LENGTH);  /* no patch */
    assert(lfu1_parse_header(c, 10, SLOT_OTA, &h) == LFU1_ERR_LENGTH);
    assert(lfu1_parse_header(c, LFU1_MAX_PACKAGE, SLOT_OTA, &h) == LFU1_OK);
    assert(lfu1_parse_header(c, LFU1_MAX_PACKAGE + 1, SLOT_OTA, &h) == LFU1_ERR_LENGTH);

    c[0] = 'X';
    assert(lfu1_parse_header(c, len, SLOT_OTA, &h) == LFU1_ERR_MAGIC);
    memcpy(c, CABECALHOS[0].cabecalho, sizeof c);

    c[4] = 0x02;  /* full image: reserved, not used in v1 */
    assert(lfu1_parse_header(c, len, SLOT_OTA, &h) == LFU1_ERR_TYPE);
    memcpy(c, CABECALHOS[0].cabecalho, sizeof c);

    for (int i = 5; i <= 7; i++) {
        c[i] = 1;
        assert(lfu1_parse_header(c, len, SLOT_OTA, &h) == LFU1_ERR_RESERVED);
        c[i] = 0;
    }

    /* target size: zero, exactly the slot, one byte above the slot */
    c[8] = c[9] = c[10] = c[11] = 0;
    assert(lfu1_parse_header(c, len, SLOT_OTA, &h) == LFU1_ERR_TARGET_SIZE);
    c[8] = 0x00; c[9] = 0x00; c[10] = 0x1A; c[11] = 0x00;   /* 0x001A0000 = 1703936 */
    assert(lfu1_parse_header(c, len, SLOT_OTA, &h) == LFU1_OK);
    assert(h.target_size == SLOT_OTA);
    c[8] = 0x01;                                             /* 1703937 */
    assert(lfu1_parse_header(c, len, SLOT_OTA, &h) == LFU1_ERR_TARGET_SIZE);
}

static void test_variante_pelas_opcoes_de_build(void)
{
    /* The 4 SKUs of build.sh: flash MB, thermocouple, wifi, oled. */
    assert(fw_variant_select(4, false, true, true) == FW_VARIANT_4MB_STANDARD);
    assert(fw_variant_select(4, true, true, true) == FW_VARIANT_4MB_THERMOCOUPLE);
    assert(fw_variant_select(2, false, true, true) == FW_VARIANT_2MB_STANDARD);
    assert(fw_variant_select(2, false, false, false) == FW_VARIANT_2MB_HEADLESS);
    /* Any other combination is not a SKU: 0, and fw_report_encode refuses 0. */
    int skus = 0;
    for (unsigned mb = 0; mb <= 8; mb++) {
        for (int bits = 0; bits < 8; bits++) {
            if (fw_variant_select(mb, bits & 1, bits & 2, bits & 4) != 0) skus++;
        }
    }
    assert(skus == 4);
    assert(fw_variant_select(2, true, true, true) == 0);     /* 2 MB with thermocouple */
    assert(fw_variant_select(4, false, false, false) == 0);  /* 4 MB headless */
    assert(fw_variant_select(4, false, true, false) == 0);   /* 4 MB without OLED */
    assert(fw_variant_select(8, false, true, true) == 0);
}

static void test_portas_reservadas(void)
{
    /* PORTAS_RESERVADAS in apps/devices/portas.py (platform side). */
    const uint8_t reservadas[] = {3, 4, 10, 11, 200, 201, 202};
    int n = 0;
    for (int p = 0; p <= 255; p++) {
        if (fw_port_is_reserved((uint8_t)p)) n++;
    }
    assert(n == (int)sizeof reservadas);
    for (size_t i = 0; i < sizeof reservadas; i++) {
        assert(fw_port_is_reserved(reservadas[i]));
    }
    assert(fw_port_is_reserved(FW_REPORT_FPORT));
    assert(!fw_port_is_reserved(1));   /* default reading port */
    assert(!fw_port_is_reserved(2));
}

int main(void)
{
    test_relatorio_bate_com_os_vetores();
    test_relatorio_recusa_codigo_fora_da_faixa();
    test_espelho_da_plataforma_recusa_os_invalidos();
    test_cabecalho_bate_com_os_vetores();
    test_cabecalho_do_pacote_real();
    test_cabecalho_invalido();
    test_variante_pelas_opcoes_de_build();
    test_portas_reservadas();
    printf("OK test_fw_contract\n");
    return 0;
}
