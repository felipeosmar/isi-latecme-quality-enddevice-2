/**
 * @file fw_sched.h
 * @brief When to send the firmware report (fPort 4). Pure C: the caller
 *        supplies the clock, so the rules run in the host tests.
 *
 * Rules (spec 6.5):
 *  - reason 1 once per boot, after the join;
 *  - reason 2 when 24 h have passed since the last report that went out;
 *  - reasons 3 and 4: 3 frames, 1 min apart, ahead of the other reasons.
 * A failed send is retried after 1 min; after 5 failures in a row, after 1 h.
 */
#ifndef FW_SCHED_H
#define FW_SCHED_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FW_SCHED_PERIOD_S         86400
#define FW_SCHED_GAP_S            60
#define FW_SCHED_SLOW_GAP_S       3600
#define FW_SCHED_FAST_TRIES       5
#define FW_SCHED_BURST_FRAMES     3
#define FW_SCHED_BURST_MAX_TRIES  10

/* All zeros = state at boot. */
typedef struct {
    bool    boot_sent;
    uint8_t fail_count;    /* failed sends in a row */
    uint8_t burst_reason;  /* 3 or 4 while burst_left > 0 */
    uint8_t burst_left;    /* frames still to go out */
    uint8_t burst_tries;   /* sends tried for this burst */
    int64_t last_ok_s;
    int64_t next_try_s;
} fw_sched_t;

/**
 * @brief Queue the 3 frames of a FUOTA outcome. They start at once.
 * @return false (state untouched) unless reason is 3 or 4
 */
bool fw_sched_notify(fw_sched_t *s, uint8_t reason);

/**
 * @brief Reason to send now, or 0 for "nothing now".
 * Call it only while the device is joined.
 */
uint8_t fw_sched_next(const fw_sched_t *s, int64_t now_s);

/**
 * @brief Record the outcome of the send that fw_sched_next() asked for.
 */
void fw_sched_done(fw_sched_t *s, uint8_t reason, bool ok, int64_t now_s);

#ifdef __cplusplus
}
#endif

#endif /* FW_SCHED_H */
