/*
 * i9100_mali_pm.h
 *
 * Pure standalone C99 Runtime PM idle power-down state machine for
 * Mali-400 MP4 on Exynos 4210 (Galaxy S2 GT-I9100).
 *
 * State transitions:
 *   OFF -> POWERING_ON -> ACTIVE -> IDLE_WAIT -> QUIESCING -> OFF
 *   QUIESCING -> QUARANTINED (irreversible if STOP_BUS or power_off fails)
 *
 * Zero XNU / OS header dependencies.
 */

#ifndef I9100_MALI_PM_H
#define I9100_MALI_PM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define I9100_MALI_PM_DEFAULT_IDLE_TIMEOUT_MS 200u

typedef enum i9100_mali_pm_state {
    I9100_MALI_PM_OFF         = 0,
    I9100_MALI_PM_POWERING_ON = 1,
    I9100_MALI_PM_ACTIVE      = 2,
    I9100_MALI_PM_IDLE_WAIT   = 3,
    I9100_MALI_PM_QUIESCING   = 4,
    I9100_MALI_PM_QUARANTINED = 5
} i9100_mali_pm_state_t;

typedef enum i9100_mali_pm_err {
    I9100_MALI_PM_OK              = 0,
    I9100_MALI_PM_ERR_INVALID     = -1,
    I9100_MALI_PM_ERR_QUARANTINED = -2,
    I9100_MALI_PM_ERR_SUSPENDED   = -3,
    I9100_MALI_PM_ERR_BUSY        = -4,
    I9100_MALI_PM_ERR_HW_FAIL     = -5,
    I9100_MALI_PM_ERR_TIMEOUT     = -6
} i9100_mali_pm_err_t;

typedef enum i9100_mali_pm_quarantine_reason {
    I9100_MALI_PM_QREASON_NONE           = 0,
    I9100_MALI_PM_QREASON_STOP_BUS_FAIL  = 1,
    I9100_MALI_PM_QREASON_POWER_OFF_FAIL = 2,
    I9100_MALI_PM_QREASON_FORCED         = 3
} i9100_mali_pm_quarantine_reason_t;

/*
 * Hardware platform callbacks injected by IOS7I9100Mali or host unit tests.
 * - power_on:      Enable PMIC/PMU/CMU rails & clocks and reset Mali-400.
 * - stop_bus:      Issue Mali-400 STOP_BUS and wait for bus idle ack.
 *                  MUST succeed before power_off is ever invoked.
 * - power_off:     Gate CMU/PMU/PMIC rails after STOP_BUS has succeeded.
 * - wait_inflight: Optional; during suspend(), wait up to timeout_ms for
 *                  in-flight jobs to drain (return 0 if drained, non-zero
 *                  on timeout).
 */
typedef struct i9100_mali_pm_hw_ops {
    int (*power_on)(void *ctx);
    int (*stop_bus)(void *ctx);
    int (*power_off)(void *ctx);
    int (*wait_inflight)(void *ctx, uint32_t timeout_ms);
} i9100_mali_pm_hw_ops_t;

typedef struct i9100_mali_pm {
    i9100_mali_pm_state_t             state;
    i9100_mali_pm_quarantine_reason_t quarantine_reason;
    uint32_t                          idle_timeout_ms;
    uint32_t                          active_jobs;
    uint32_t                          suspended;
    uint64_t                          idle_since_ms;
    uint32_t                          power_on_count;
    uint32_t                          power_off_count;
    uint32_t                          stop_bus_count;
    uint32_t                          error_count;
    uint32_t                          rejected_jobs;
    i9100_mali_pm_hw_ops_t            hw_ops;
    void                             *hw_ctx;
} i9100_mali_pm_t;

/* Initialize state machine in OFF state. */
int i9100_mali_pm_init(i9100_mali_pm_t *pm,
                       const i9100_mali_pm_hw_ops_t *hw_ops,
                       void *hw_ctx,
                       uint32_t idle_timeout_ms);

/* Acquire GPU power reference before submitting a job. */
int i9100_mali_pm_acquire_job(i9100_mali_pm_t *pm, uint64_t now_ms);

/* Release GPU power reference when an in-flight job completes. */
int i9100_mali_pm_release_job(i9100_mali_pm_t *pm, uint64_t now_ms);

/* Periodic/timer tick to advance IDLE_WAIT -> QUIESCING -> OFF. */
int i9100_mali_pm_tick(i9100_mali_pm_t *pm, uint64_t now_ms);

/*
 * System sleep / display-off forced suspend.
 * Rejects new jobs, waits boundedly for in-flight jobs (via wait_inflight),
 * then executes STOP_BUS -> power_off quiesce without losing quarantine.
 */
int i9100_mali_pm_suspend(i9100_mali_pm_t *pm,
                          uint64_t now_ms,
                          uint32_t drain_timeout_ms);

/*
 * System resume / display-on.
 * Keeps GPU in OFF for lazy power-on; never clears QUARANTINED state.
 */
int i9100_mali_pm_resume(i9100_mali_pm_t *pm, uint64_t now_ms);

/* Irreversibly quarantine the GPU (e.g., on unrecoverable MMU/bus fault). */
void i9100_mali_pm_force_quarantine(i9100_mali_pm_t *pm,
                                    i9100_mali_pm_quarantine_reason_t reason);

/* Accessors */
i9100_mali_pm_state_t i9100_mali_pm_get_state(const i9100_mali_pm_t *pm);
int                   i9100_mali_pm_is_quarantined(const i9100_mali_pm_t *pm);
const char           *i9100_mali_pm_state_name(i9100_mali_pm_state_t state);

#ifdef __cplusplus
}
#endif

#endif /* I9100_MALI_PM_H */
