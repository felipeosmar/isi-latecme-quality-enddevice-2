/**
 * @file fw_sched.c
 * @brief Firmware report schedule (pure C)
 */
#include "fw_sched.h"

#include "fw_contract.h"

bool fw_sched_notify(fw_sched_t *s, uint8_t reason)
{
    if (reason != FW_REASON_FUOTA_APPLIED && reason != FW_REASON_FUOTA_FAILED) {
        return false;
    }
    s->burst_reason = reason;
    s->burst_left = FW_SCHED_BURST_FRAMES;
    s->burst_tries = 0;
    s->next_try_s = 0;
    return true;
}

uint8_t fw_sched_next(const fw_sched_t *s, int64_t now_s)
{
    if (now_s < s->next_try_s) {
        return 0;
    }
    if (s->burst_left > 0) {
        return s->burst_reason;
    }
    if (!s->boot_sent) {
        return FW_REASON_BOOT;
    }
    if (now_s - s->last_ok_s >= FW_SCHED_PERIOD_S) {
        return FW_REASON_PERIODIC;
    }
    return 0;
}

void fw_sched_done(fw_sched_t *s, uint8_t reason, bool ok, int64_t now_s)
{
    bool is_burst = (reason == FW_REASON_FUOTA_APPLIED || reason == FW_REASON_FUOTA_FAILED);

    if (ok) {
        s->last_ok_s = now_s;
        s->fail_count = 0;
    } else if (s->fail_count < UINT8_MAX) {
        s->fail_count++;
    }

    if (is_burst && (s->burst_left == 0 || s->burst_reason != reason)) {
        /* fw_sched_notify() replaced this burst while the frame was on air:
         * the new one keeps its own counters and its immediate start. */
        return;
    }

    s->next_try_s = now_s + (s->fail_count >= FW_SCHED_FAST_TRIES ? FW_SCHED_SLOW_GAP_S
                                                                   : FW_SCHED_GAP_S);
    if (is_burst) {
        s->burst_tries++;
        if (ok) {
            s->burst_left--;
        }
        if (s->burst_tries >= FW_SCHED_BURST_MAX_TRIES) {
            s->burst_left = 0;
        }
    } else if (reason == FW_REASON_BOOT && ok) {
        s->boot_sent = true;
    }
}
