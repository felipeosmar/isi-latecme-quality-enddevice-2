#include <assert.h>
#include <stdio.h>
#include "fw_contract.h"
#include "fw_sched.h"

#define BOOT     FW_REASON_BOOT
#define PERIODIC FW_REASON_PERIODIC
#define APPLIED  FW_REASON_FUOTA_APPLIED
#define FAILED   FW_REASON_FUOTA_FAILED

static void test_boot_uma_vez_por_boot(void)
{
    fw_sched_t s = {0};
    assert(fw_sched_next(&s, 0) == BOOT);
    assert(fw_sched_next(&s, 40) == BOOT);          /* still pending until it goes out */
    fw_sched_done(&s, BOOT, true, 40);
    assert(fw_sched_next(&s, 41) == 0);
    assert(fw_sched_next(&s, 40 + 3600) == 0);
}

static void test_periodico_24h_depois_do_ultimo_envio(void)
{
    fw_sched_t s = {0};
    fw_sched_done(&s, BOOT, true, 100);
    assert(fw_sched_next(&s, 100 + FW_SCHED_PERIOD_S - 1) == 0);
    assert(fw_sched_next(&s, 100 + FW_SCHED_PERIOD_S) == PERIODIC);
    fw_sched_done(&s, PERIODIC, true, 100 + FW_SCHED_PERIOD_S);
    assert(fw_sched_next(&s, 100 + FW_SCHED_PERIOD_S + 60) == 0);
    assert(fw_sched_next(&s, 100 + 2 * FW_SCHED_PERIOD_S - 1) == 0);
    assert(fw_sched_next(&s, 100 + 2 * FW_SCHED_PERIOD_S) == PERIODIC);
}

static void test_falha_repete_em_1_min_e_depois_em_1_h(void)
{
    fw_sched_t s = {0};
    int64_t t = 0;
    for (int i = 1; i < FW_SCHED_FAST_TRIES; i++) {  /* failures 1..4: 1 min */
        assert(fw_sched_next(&s, t) == BOOT);
        fw_sched_done(&s, BOOT, false, t);
        assert(fw_sched_next(&s, t + FW_SCHED_GAP_S - 1) == 0);
        t += FW_SCHED_GAP_S;
    }
    assert(fw_sched_next(&s, t) == BOOT);            /* failure 5: 1 h from now on */
    fw_sched_done(&s, BOOT, false, t);
    assert(fw_sched_next(&s, t + FW_SCHED_GAP_S) == 0);
    assert(fw_sched_next(&s, t + FW_SCHED_SLOW_GAP_S - 1) == 0);
    t += FW_SCHED_SLOW_GAP_S;
    assert(fw_sched_next(&s, t) == BOOT);
    fw_sched_done(&s, BOOT, true, t);                /* success clears the count */
    assert(s.fail_count == 0 && s.boot_sent);
    assert(fw_sched_next(&s, t + FW_SCHED_PERIOD_S) == PERIODIC);
    fw_sched_done(&s, PERIODIC, false, t + FW_SCHED_PERIOD_S);
    assert(fw_sched_next(&s, t + FW_SCHED_PERIOD_S + FW_SCHED_GAP_S) == PERIODIC);
}

static void test_resultado_do_fuota_3_quadros_com_1_min(void)
{
    fw_sched_t s = {0};
    fw_sched_done(&s, BOOT, true, 10);
    assert(fw_sched_next(&s, 20) == 0);
    assert(fw_sched_notify(&s, APPLIED));
    int64_t t = 20;
    for (int i = 0; i < FW_SCHED_BURST_FRAMES; i++) {
        assert(fw_sched_next(&s, t) == APPLIED);     /* the first one starts at once */
        fw_sched_done(&s, APPLIED, true, t);
        assert(fw_sched_next(&s, t + FW_SCHED_GAP_S - 1) == 0);
        t += FW_SCHED_GAP_S;
    }
    assert(fw_sched_next(&s, t) == 0);               /* 3 frames and no more */
    assert(fw_sched_next(&s, t + 3600) == 0);
}

static void test_resultado_do_fuota_passa_na_frente_do_boot(void)
{
    fw_sched_t s = {0};
    assert(fw_sched_notify(&s, FAILED));
    int64_t t = 0;
    for (int i = 0; i < FW_SCHED_BURST_FRAMES; i++) {
        assert(fw_sched_next(&s, t) == FAILED);
        fw_sched_done(&s, FAILED, true, t);
        t += FW_SCHED_GAP_S;
    }
    assert(fw_sched_next(&s, t) == BOOT);            /* reason 1 still goes out */
    fw_sched_done(&s, BOOT, true, t);
    assert(fw_sched_next(&s, t + FW_SCHED_GAP_S) == 0);
}

static void test_quadro_perdido_nao_conta(void)
{
    fw_sched_t s = {0};
    fw_sched_done(&s, BOOT, true, 0);
    fw_sched_notify(&s, APPLIED);
    fw_sched_done(&s, APPLIED, false, 0);
    assert(s.burst_left == FW_SCHED_BURST_FRAMES);
    assert(fw_sched_next(&s, FW_SCHED_GAP_S) == APPLIED);
}

static void test_resultado_do_fuota_desiste_depois_de_10_tentativas(void)
{
    fw_sched_t s = {0};
    fw_sched_done(&s, BOOT, true, 0);
    fw_sched_notify(&s, FAILED);
    int64_t t = 0;
    int tries = 0;
    while (fw_sched_next(&s, t) == FAILED) {
        fw_sched_done(&s, FAILED, false, t);
        tries++;
        t += FW_SCHED_SLOW_GAP_S;
        assert(tries <= FW_SCHED_BURST_MAX_TRIES);
    }
    assert(tries == FW_SCHED_BURST_MAX_TRIES);
    assert(fw_sched_next(&s, t) == 0);
}

static void test_cada_resultado_tem_as_suas_10_tentativas(void)
{
    fw_sched_t s = {0};
    fw_sched_done(&s, BOOT, true, 0);
    fw_sched_notify(&s, FAILED);
    int64_t t = 0;
    for (int i = 0; i < FW_SCHED_BURST_FRAMES; i++) {  /* first outcome: 3 sends */
        fw_sched_done(&s, FAILED, true, t);
        t += FW_SCHED_GAP_S;
    }
    fw_sched_notify(&s, APPLIED);                      /* second outcome */
    int tries = 0;
    while (fw_sched_next(&s, t) == APPLIED) {
        fw_sched_done(&s, APPLIED, false, t);
        tries++;
        t += FW_SCHED_SLOW_GAP_S;
        assert(tries <= FW_SCHED_BURST_MAX_TRIES);
    }
    assert(tries == FW_SCHED_BURST_MAX_TRIES);
}

static void test_notify_so_aceita_motivo_3_e_4(void)
{
    fw_sched_t s = {0};
    assert(!fw_sched_notify(&s, 0));
    assert(!fw_sched_notify(&s, BOOT));
    assert(!fw_sched_notify(&s, PERIODIC));
    assert(!fw_sched_notify(&s, 5));
    assert(s.burst_left == 0);
    assert(fw_sched_next(&s, 0) == BOOT);
}

static void test_novo_resultado_durante_o_envio_do_anterior(void)
{
    fw_sched_t s = {0};
    fw_sched_done(&s, BOOT, true, 0);
    fw_sched_notify(&s, FAILED);
    assert(fw_sched_next(&s, 5) == FAILED);
    fw_sched_notify(&s, APPLIED);                    /* arrives while FAILED is on air */
    fw_sched_done(&s, FAILED, true, 6);
    assert(s.burst_left == FW_SCHED_BURST_FRAMES);   /* the new burst is intact */
    assert(fw_sched_next(&s, 6) == APPLIED);         /* and starts at once */
}

int main(void)
{
    test_boot_uma_vez_por_boot();
    test_periodico_24h_depois_do_ultimo_envio();
    test_falha_repete_em_1_min_e_depois_em_1_h();
    test_resultado_do_fuota_3_quadros_com_1_min();
    test_resultado_do_fuota_passa_na_frente_do_boot();
    test_quadro_perdido_nao_conta();
    test_resultado_do_fuota_desiste_depois_de_10_tentativas();
    test_cada_resultado_tem_as_suas_10_tentativas();
    test_notify_so_aceita_motivo_3_e_4();
    test_novo_resultado_durante_o_envio_do_anterior();
    printf("OK test_fw_sched\n");
    return 0;
}
