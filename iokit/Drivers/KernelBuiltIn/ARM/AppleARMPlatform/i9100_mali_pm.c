/*
 * i9100_mali_pm.c
 *
 * Pure standalone C99 implementation of Mali-400 MP4 Runtime PM idle
 * power-down state machine for Exynos 4210 (Galaxy S2 GT-I9100).
 */

#include "i9100_mali_pm.h"

#if !defined(KERNEL) && !defined(XNU_KERNEL_PRIVATE)
#include <stddef.h>
#endif
#ifndef NULL
#define NULL ((void *)0)
#endif

static void i9100_mali_pm_enter_quarantine(i9100_mali_pm_t *pm,
                                           i9100_mali_pm_quarantine_reason_t reason)
{
    if (pm->state != I9100_MALI_PM_QUARANTINED) {
        pm->state = I9100_MALI_PM_QUARANTINED;
        pm->quarantine_reason = reason;
    }
    pm->error_count++;
}

/*
 * Perform ordered quiesce sequence:
 *   1. Transition to QUIESCING
 *   2. Issue STOP_BUS (mandatory before cutting clocks/power)
 *   3. If STOP_BUS fails -> QUARANTINED (never call power_off on active bus!)
 *   4. Call power_off (PMU/CMU/PMIC)
 *   5. If power_off fails -> QUARANTINED
 *   6. Transition to OFF
 */
static int i9100_mali_pm_quiesce_and_off(i9100_mali_pm_t *pm)
{
    int rc;

    if (pm->state == I9100_MALI_PM_QUARANTINED) {
        return I9100_MALI_PM_ERR_QUARANTINED;
    }
    if (pm->state == I9100_MALI_PM_OFF) {
        return I9100_MALI_PM_OK;
    }

    pm->state = I9100_MALI_PM_QUIESCING;
    pm->stop_bus_count++;
    rc = pm->hw_ops.stop_bus(pm->hw_ctx);
    if (rc != 0) {
        /* Hard invariant: NEVER power off an active or un-stopped bus. */
        i9100_mali_pm_enter_quarantine(pm, I9100_MALI_PM_QREASON_STOP_BUS_FAIL);
        return I9100_MALI_PM_ERR_QUARANTINED;
    }

    rc = pm->hw_ops.power_off(pm->hw_ctx);
    if (rc != 0) {
        i9100_mali_pm_enter_quarantine(pm, I9100_MALI_PM_QREASON_POWER_OFF_FAIL);
        return I9100_MALI_PM_ERR_QUARANTINED;
    }

    pm->power_off_count++;
    pm->active_jobs = 0u;
    pm->idle_since_ms = 0u;
    pm->state = I9100_MALI_PM_OFF;
    return I9100_MALI_PM_OK;
}

int i9100_mali_pm_init(i9100_mali_pm_t *pm,
                       const i9100_mali_pm_hw_ops_t *hw_ops,
                       void *hw_ctx,
                       uint32_t idle_timeout_ms)
{
    if (pm == NULL || hw_ops == NULL ||
        hw_ops->power_on == NULL ||
        hw_ops->stop_bus == NULL ||
        hw_ops->power_off == NULL) {
        return I9100_MALI_PM_ERR_INVALID;
    }

    { volatile unsigned char *p = (volatile unsigned char *)pm; for (uint32_t i = 0; i < (uint32_t)sizeof(*pm); i++) p[i] = 0; }
    pm->state = I9100_MALI_PM_OFF;
    pm->quarantine_reason = I9100_MALI_PM_QREASON_NONE;
    pm->idle_timeout_ms = idle_timeout_ms;
    pm->hw_ops = *hw_ops;
    pm->hw_ctx = hw_ctx;
    return I9100_MALI_PM_OK;
}

int i9100_mali_pm_acquire_job(i9100_mali_pm_t *pm, uint64_t now_ms)
{
    int rc;

    (void)now_ms;
    if (pm == NULL) {
        return I9100_MALI_PM_ERR_INVALID;
    }
    if (pm->state == I9100_MALI_PM_QUARANTINED) {
        pm->rejected_jobs++;
        return I9100_MALI_PM_ERR_QUARANTINED;
    }
    if (pm->suspended != 0u) {
        pm->rejected_jobs++;
        return I9100_MALI_PM_ERR_SUSPENDED;
    }

    if (pm->state == I9100_MALI_PM_ACTIVE) {
        if (pm->active_jobs == 0xFFFFFFFFu) {
            pm->error_count++;
            return I9100_MALI_PM_ERR_BUSY;
        }
        pm->active_jobs++;
        return I9100_MALI_PM_OK;
    }

    if (pm->state == I9100_MALI_PM_IDLE_WAIT) {
        /* Cancel idle countdown without touching PMIC/CMU/PMU */
        pm->idle_since_ms = 0u;
        pm->state = I9100_MALI_PM_ACTIVE;
        pm->active_jobs = 1u;
        return I9100_MALI_PM_OK;
    }

    if (pm->state == I9100_MALI_PM_OFF) {
        pm->state = I9100_MALI_PM_POWERING_ON;
        rc = pm->hw_ops.power_on(pm->hw_ctx);
        if (rc != 0) {
            pm->error_count++;
            pm->state = I9100_MALI_PM_OFF;
            return I9100_MALI_PM_ERR_HW_FAIL;
        }
        pm->power_on_count++;
        pm->state = I9100_MALI_PM_ACTIVE;
        pm->active_jobs = 1u;
        return I9100_MALI_PM_OK;
    }

    /* POWERING_ON or QUIESCING re-entry */
    pm->rejected_jobs++;
    return I9100_MALI_PM_ERR_BUSY;
}

int i9100_mali_pm_release_job(i9100_mali_pm_t *pm, uint64_t now_ms)
{
    if (pm == NULL) {
        return I9100_MALI_PM_ERR_INVALID;
    }
    if (pm->state == I9100_MALI_PM_QUARANTINED) {
        if (pm->active_jobs > 0u) {
            pm->active_jobs--;
        }
        return I9100_MALI_PM_ERR_QUARANTINED;
    }
    if (pm->active_jobs == 0u || pm->state != I9100_MALI_PM_ACTIVE) {
        pm->error_count++;
        return I9100_MALI_PM_ERR_INVALID;
    }

    pm->active_jobs--;
    if (pm->active_jobs == 0u) {
        pm->idle_since_ms = now_ms;
        if (pm->idle_timeout_ms == 0u) {
            return i9100_mali_pm_quiesce_and_off(pm);
        }
        pm->state = I9100_MALI_PM_IDLE_WAIT;
    }

    return I9100_MALI_PM_OK;
}

int i9100_mali_pm_tick(i9100_mali_pm_t *pm, uint64_t now_ms)
{
    if (pm == NULL) {
        return I9100_MALI_PM_ERR_INVALID;
    }
    if (pm->state == I9100_MALI_PM_QUARANTINED) {
        return I9100_MALI_PM_ERR_QUARANTINED;
    }
    if (pm->state != I9100_MALI_PM_IDLE_WAIT) {
        return I9100_MALI_PM_OK;
    }
    if (pm->active_jobs != 0u) {
        /* Defensive invariant check */
        pm->state = I9100_MALI_PM_ACTIVE;
        return I9100_MALI_PM_OK;
    }

    if (now_ms >= pm->idle_since_ms &&
        (now_ms - pm->idle_since_ms) >= (uint64_t)pm->idle_timeout_ms) {
        return i9100_mali_pm_quiesce_and_off(pm);
    }

    return I9100_MALI_PM_OK;
}

int i9100_mali_pm_suspend(i9100_mali_pm_t *pm,
                          uint64_t now_ms,
                          uint32_t drain_timeout_ms)
{
    int drain_timed_out = 0;
    int rc;

    (void)now_ms;
    if (pm == NULL) {
        return I9100_MALI_PM_ERR_INVALID;
    }

    /* Block new submissions immediately */
    pm->suspended = 1u;

    /* Preserve quarantine protection across suspend */
    if (pm->state == I9100_MALI_PM_QUARANTINED) {
        return I9100_MALI_PM_ERR_QUARANTINED;
    }
    if (pm->state == I9100_MALI_PM_OFF) {
        return I9100_MALI_PM_OK;
    }

    /* Wait boundedly for in-flight jobs if GPU is currently ACTIVE */
    if (pm->active_jobs > 0u) {
        if (pm->hw_ops.wait_inflight != NULL) {
            int wait_rc = pm->hw_ops.wait_inflight(pm->hw_ctx, drain_timeout_ms);
            if (wait_rc != 0 || pm->active_jobs > 0u) {
                drain_timed_out = 1;
            }
        } else {
            drain_timed_out = 1;
        }
    }

    /*
     * Even if in-flight drain timed out, proceed to ordered quiesce
     * (STOP_BUS -> power_off). If STOP_BUS fails because the bus is wedged,
     * i9100_mali_pm_quiesce_and_off() skips power_off and enters QUARANTINED.
     */
    rc = i9100_mali_pm_quiesce_and_off(pm);
    if (rc != I9100_MALI_PM_OK) {
        return rc;
    }
    if (drain_timed_out != 0) {
        pm->error_count++;
        return I9100_MALI_PM_ERR_TIMEOUT;
    }
    return I9100_MALI_PM_OK;
}

int i9100_mali_pm_resume(i9100_mali_pm_t *pm, uint64_t now_ms)
{
    (void)now_ms;
    if (pm == NULL) {
        return I9100_MALI_PM_ERR_INVALID;
    }
    /* Quarantine is strictly irreversible across suspend/resume */
    if (pm->state == I9100_MALI_PM_QUARANTINED) {
        return I9100_MALI_PM_ERR_QUARANTINED;
    }
    pm->suspended = 0u;
    /* Remain in OFF for lazy power-on on next job */
    return I9100_MALI_PM_OK;
}

void i9100_mali_pm_force_quarantine(i9100_mali_pm_t *pm,
                                    i9100_mali_pm_quarantine_reason_t reason)
{
    if (pm == NULL) {
        return;
    }
    if (reason == I9100_MALI_PM_QREASON_NONE) {
        reason = I9100_MALI_PM_QREASON_FORCED;
    }
    i9100_mali_pm_enter_quarantine(pm, reason);
}

i9100_mali_pm_state_t i9100_mali_pm_get_state(const i9100_mali_pm_t *pm)
{
    if (pm == NULL) {
        return I9100_MALI_PM_QUARANTINED;
    }
    return pm->state;
}

int i9100_mali_pm_is_quarantined(const i9100_mali_pm_t *pm)
{
    if (pm == NULL) {
        return 1;
    }
    return (pm->state == I9100_MALI_PM_QUARANTINED) ? 1 : 0;
}

const char *i9100_mali_pm_state_name(i9100_mali_pm_state_t state)
{
    switch (state) {
        case I9100_MALI_PM_OFF:         return "OFF";
        case I9100_MALI_PM_POWERING_ON: return "POWERING_ON";
        case I9100_MALI_PM_ACTIVE:      return "ACTIVE";
        case I9100_MALI_PM_IDLE_WAIT:   return "IDLE_WAIT";
        case I9100_MALI_PM_QUIESCING:   return "QUIESCING";
        case I9100_MALI_PM_QUARANTINED: return "QUARANTINED";
        default:                        return "UNKNOWN";
    }
}
