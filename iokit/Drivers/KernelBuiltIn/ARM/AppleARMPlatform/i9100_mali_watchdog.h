/*
 * i9100_mali_watchdog.h
 *
 * AppCompat #3: Mali-400 MP4 (Utgard) GP/PP Bounded Watchdog,
 * MMU Page-Fault Decoder & Rogue-Context Quarantine, and
 * FIMD FB0/FB1 Tear-Free Flip Fence + Safe-Copy Auto-Degrade.
 *
 * Target: Samsung Galaxy S2 GT-I9100 (Exynos 4210 / iOS 6 Unified Port).
 *
 * Hard Invariants:
 *   - Pure freestanding C99, -nostdinc safe (zero stddef/stdbool/string/stdint)
 *   - VFP=0 (zero floating-point types or operations)
 *   - N_UNDF=0 (zero runtime division or modulo operators)
 *   - Zero hardware MMIO traffic when idle (preserves Wave 127G champion boot
 *     and i9100nosound=1 boot-arg contract)
 *
 * Hardware Register References:
 *   - Linux drivers/gpu/drm/lima/lima_regs.h (Utgard GP, PP0..PP3, 5xMMU, L2)
 *   - GT-I9100 verified Mali-400 MP4 core (i9100_mali_v2.{h,c}, i9100_mali_submit.h)
 *   - GT-I9100 God-Mode #1 Zero-Copy WB[0] -> FIMD FB0/FB1 (0x09800000 / 0x09A00000)
 */

#ifndef I9100_MALI_WATCHDOG_H
#define I9100_MALI_WATCHDOG_H

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * -nostdinc-Safe Fixed-Width Integer Types
 * ========================================================================= */
#if defined(__UINT8_TYPE__)
typedef __UINT8_TYPE__   mali_wd_u8_t;
typedef __UINT16_TYPE__  mali_wd_u16_t;
typedef __UINT32_TYPE__  mali_wd_u32_t;
typedef __UINT64_TYPE__  mali_wd_u64_t;
typedef __INT32_TYPE__   mali_wd_s32_t;
#else
typedef unsigned char      mali_wd_u8_t;
typedef unsigned short     mali_wd_u16_t;
typedef unsigned int       mali_wd_u32_t;
typedef unsigned long long mali_wd_u64_t;
typedef int                mali_wd_s32_t;
#endif

/* =========================================================================
 * Mali-400 MP4 Utgard Hardware Register Map (Exynos 4210 @ 0x13000000)
 * ========================================================================= */

/* Core indices & bitmasks */
#define I9100_MALI_WD_CORE_GP            0U
#define I9100_MALI_WD_CORE_PP0           1U
#define I9100_MALI_WD_CORE_PP1           2U
#define I9100_MALI_WD_CORE_PP2           3U
#define I9100_MALI_WD_CORE_PP3           4U
#define I9100_MALI_WD_NUM_CORES          5U
#define I9100_MALI_WD_NUM_PP             4U

#define I9100_MALI_WD_MASK_GP            (1U << 0)
#define I9100_MALI_WD_MASK_PP0           (1U << 1)
#define I9100_MALI_WD_MASK_PP1           (1U << 2)
#define I9100_MALI_WD_MASK_PP2           (1U << 3)
#define I9100_MALI_WD_MASK_PP3           (1U << 4)
#define I9100_MALI_WD_MASK_ALL_PP        0x1EU
#define I9100_MALI_WD_MASK_ALL_CORES     0x1FU

/* GP registers (base 0x0000) */
#define I9100_MALI_WD_GP_BASE            0x0000U
#define I9100_MALI_WD_GP_CMD             0x0020U
#define I9100_MALI_WD_GP_INT_RAWSTAT     0x0024U
#define I9100_MALI_WD_GP_INT_CLEAR       0x0028U
#define I9100_MALI_WD_GP_INT_MASK        0x002CU
#define I9100_MALI_WD_GP_INT_STAT        0x0030U
#define I9100_MALI_WD_GP_STATUS          0x0068U

#define I9100_MALI_WD_GP_CMD_RESET       (1U << 5)
#define I9100_MALI_WD_GP_CMD_STOP_BUS    (1U << 9)
#define I9100_MALI_WD_GP_CMD_SOFT_RESET  (1U << 10)

#define I9100_MALI_WD_GP_IRQ_VS_END      (1U << 0)
#define I9100_MALI_WD_GP_IRQ_PLBU_END    (1U << 1)
#define I9100_MALI_WD_GP_IRQ_OOM         (1U << 2)
#define I9100_MALI_WD_GP_IRQ_HANG        (1U << 5)
#define I9100_MALI_WD_GP_IRQ_FORCE_HANG  (1U << 6)
#define I9100_MALI_WD_GP_IRQ_WB_ERR      (1U << 9)
#define I9100_MALI_WD_GP_IRQ_SYNC_ERR    (1U << 10)
#define I9100_MALI_WD_GP_IRQ_BUS_ERR     (1U << 11)
#define I9100_MALI_WD_GP_IRQ_BUS_STOPPED (1U << 12)
#define I9100_MALI_WD_GP_IRQ_VS_INV_CMD  (1U << 13)
#define I9100_MALI_WD_GP_IRQ_PLB_INV_CMD (1U << 14)
#define I9100_MALI_WD_GP_IRQ_RESET_DONE  (1U << 19)
#define I9100_MALI_WD_GP_IRQ_SEM_UFLOW   (1U << 20)
#define I9100_MALI_WD_GP_IRQ_SEM_OFLOW   (1U << 21)
#define I9100_MALI_WD_GP_IRQ_PTR_OOB     (1U << 22)

#define I9100_MALI_WD_GP_IRQ_DONE_MASK \
    (I9100_MALI_WD_GP_IRQ_VS_END | I9100_MALI_WD_GP_IRQ_PLBU_END)

#define I9100_MALI_WD_GP_IRQ_ERR_MASK ( \
    I9100_MALI_WD_GP_IRQ_OOM         | \
    I9100_MALI_WD_GP_IRQ_HANG        | \
    I9100_MALI_WD_GP_IRQ_FORCE_HANG  | \
    I9100_MALI_WD_GP_IRQ_WB_ERR      | \
    I9100_MALI_WD_GP_IRQ_SYNC_ERR    | \
    I9100_MALI_WD_GP_IRQ_BUS_ERR     | \
    I9100_MALI_WD_GP_IRQ_VS_INV_CMD  | \
    I9100_MALI_WD_GP_IRQ_PLB_INV_CMD | \
    I9100_MALI_WD_GP_IRQ_SEM_UFLOW   | \
    I9100_MALI_WD_GP_IRQ_SEM_OFLOW   | \
    I9100_MALI_WD_GP_IRQ_PTR_OOB )

#define I9100_MALI_WD_GP_IRQ_MASK_DEFAULT \
    (I9100_MALI_WD_GP_IRQ_DONE_MASK | I9100_MALI_WD_GP_IRQ_ERR_MASK)

/* L2 Cache registers (base 0x1000) */
#define I9100_MALI_WD_L2_STATUS          0x1008U
#define I9100_MALI_WD_L2_COMMAND         0x1010U
#define I9100_MALI_WD_L2_CLEAR_ALL       (1U << 0)

/* 5x MMU bases: GP=0x3000, PP0=0x4000, PP1=0x5000, PP2=0x6000, PP3=0x7000 */
#define I9100_MALI_WD_MMU_BASE(idx)      (0x3000U + (((mali_wd_u32_t)(idx)) << 12))
#define I9100_MALI_WD_MMU_DTE_ADDR       0x0000U
#define I9100_MALI_WD_MMU_STATUS         0x0004U
#define I9100_MALI_WD_MMU_COMMAND        0x0008U
#define I9100_MALI_WD_MMU_PAGE_FAULT_ADDR 0x000CU
#define I9100_MALI_WD_MMU_ZAP_ONE_LINE   0x0010U
#define I9100_MALI_WD_MMU_INT_RAWSTAT    0x0014U
#define I9100_MALI_WD_MMU_INT_CLEAR      0x0018U
#define I9100_MALI_WD_MMU_INT_MASK       0x001CU
#define I9100_MALI_WD_MMU_INT_STATUS     0x0020U

/* MMU_STATUS bits (lima_regs.h) */
#define I9100_MALI_WD_MMU_STAT_PAGING    (1U << 0)
#define I9100_MALI_WD_MMU_STAT_FAULT     (1U << 1)
#define I9100_MALI_WD_MMU_STAT_STALL     (1U << 2)
#define I9100_MALI_WD_MMU_STAT_IDLE      (1U << 3)
#define I9100_MALI_WD_MMU_STAT_REPLAY    (1U << 4)
#define I9100_MALI_WD_MMU_STAT_IS_WRITE  (1U << 5)
#define I9100_MALI_WD_MMU_STAT_BUS_SHIFT 6U
#define I9100_MALI_WD_MMU_STAT_BUS_MASK  0x1FU

/* MMU_INT bits (lima_regs.h) */
#define I9100_MALI_WD_MMU_INT_PAGE_FAULT (1U << 0)
#define I9100_MALI_WD_MMU_INT_BUS_ERROR  (1U << 1)
#define I9100_MALI_WD_MMU_INT_ALL        0x03U

/* MMU_COMMAND values (lima_regs.h) */
#define I9100_MALI_WD_MMU_CMD_ENABLE_PAGING  0U
#define I9100_MALI_WD_MMU_CMD_DISABLE_PAGING 1U
#define I9100_MALI_WD_MMU_CMD_ENABLE_STALL   2U
#define I9100_MALI_WD_MMU_CMD_DISABLE_STALL  3U
#define I9100_MALI_WD_MMU_CMD_ZAP_CACHE      4U
#define I9100_MALI_WD_MMU_CMD_FAULT_DONE     5U
#define I9100_MALI_WD_MMU_CMD_HARD_RESET     6U

/* PP0..PP3 registers: base = 0x8000 + (pp_idx << 13) */
#define I9100_MALI_WD_PP_BASE(pp_idx)    (0x8000U + (((mali_wd_u32_t)(pp_idx)) << 13))
#define I9100_MALI_WD_PP_WB0_TYPE        0x0100U
#define I9100_MALI_WD_PP_WB0_ADDR        0x0104U
#define I9100_MALI_WD_PP_STATUS          0x1008U
#define I9100_MALI_WD_PP_CTRL            0x100CU
#define I9100_MALI_WD_PP_INT_RAWSTAT     0x1020U
#define I9100_MALI_WD_PP_INT_CLEAR       0x1024U
#define I9100_MALI_WD_PP_INT_MASK        0x1028U
#define I9100_MALI_WD_PP_INT_STATUS      0x102CU

#define I9100_MALI_WD_PP_WB0_TYPE_COLOR  0x02U

#define I9100_MALI_WD_PP_CTRL_STOP_BUS    (1U << 0)
#define I9100_MALI_WD_PP_CTRL_FLUSH       (1U << 1)
#define I9100_MALI_WD_PP_CTRL_FORCE_RESET (1U << 2)
#define I9100_MALI_WD_PP_CTRL_START       (1U << 3)
#define I9100_MALI_WD_PP_CTRL_SOFT_RESET  (1U << 4)

#define I9100_MALI_WD_PP_IRQ_EOF          (1U << 0)
#define I9100_MALI_WD_PP_IRQ_HANG         (1U << 2)
#define I9100_MALI_WD_PP_IRQ_FORCE_HANG   (1U << 3)
#define I9100_MALI_WD_PP_IRQ_BUS_ERR      (1U << 4)
#define I9100_MALI_WD_PP_IRQ_BUS_STOP     (1U << 5)
#define I9100_MALI_WD_PP_IRQ_WB_ERR       (1U << 8)
#define I9100_MALI_WD_PP_IRQ_INV_PLIST    (1U << 9)
#define I9100_MALI_WD_PP_IRQ_STACK_UFLOW  (1U << 10)
#define I9100_MALI_WD_PP_IRQ_STACK_OFLOW  (1U << 11)
#define I9100_MALI_WD_PP_IRQ_RESET_DONE   (1U << 12)

#define I9100_MALI_WD_PP_IRQ_ERR_MASK ( \
    I9100_MALI_WD_PP_IRQ_HANG        | \
    I9100_MALI_WD_PP_IRQ_FORCE_HANG  | \
    I9100_MALI_WD_PP_IRQ_BUS_ERR     | \
    I9100_MALI_WD_PP_IRQ_WB_ERR      | \
    I9100_MALI_WD_PP_IRQ_INV_PLIST   | \
    I9100_MALI_WD_PP_IRQ_STACK_UFLOW | \
    I9100_MALI_WD_PP_IRQ_STACK_OFLOW )

#define I9100_MALI_WD_PP_IRQ_MASK_DEFAULT \
    (I9100_MALI_WD_PP_IRQ_EOF | I9100_MALI_WD_PP_IRQ_ERR_MASK)

/* God-Mode #1 FIMD FB0 / FB1 Mali GPU Virtual Addresses (PT slot 38) */
#define I9100_MALI_WD_FB0_VA             0x09800000U
#define I9100_MALI_WD_FB1_VA             0x09A00000U

/* Fixed-size table capacities (powers of two -> bitmask indexing, zero '%') */
#define I9100_MALI_WD_MAX_CTXS           16U
#define I9100_MALI_WD_FAULT_RING_SIZE    16U
#define I9100_MALI_WD_FAULT_RING_MASK    (I9100_MALI_WD_FAULT_RING_SIZE - 1U)

/* Default policy thresholds */
#define I9100_MALI_WD_DEFAULT_TIMEOUT_TICKS  500U
#define I9100_MALI_WD_DEFAULT_MAX_CTX_FAULTS 3U
#define I9100_MALI_WD_DEFAULT_HEAL_FRAMES    5U
#define I9100_MALI_WD_DEFAULT_RESET_POLLS    64U

/* =========================================================================
 * Return Codes & Poll Events
 * ========================================================================= */
enum {
    I9100_MALI_WD_OK                  =  0,
    I9100_MALI_WD_ERR_INVAL           = -1,
    I9100_MALI_WD_ERR_BUSY            = -2,
    I9100_MALI_WD_ERR_CTX_QUARANTINED = -3,
    I9100_MALI_WD_ERR_CTX_FULL        = -4,
    I9100_MALI_WD_ERR_RESET_TIMEOUT   = -5,
    I9100_MALI_WD_ERR_WB_MISMATCH     = -6,
    I9100_MALI_WD_ERR_NOT_FOUND       = -7
};

enum {
    I9100_MALI_WD_EVT_IDLE            = 0U,
    I9100_MALI_WD_EVT_RUNNING         = 1U,
    I9100_MALI_WD_EVT_COMPLETED       = 2U,
    I9100_MALI_WD_EVT_HANG_RECOVERED  = 3U,
    I9100_MALI_WD_EVT_MMU_FAULT       = 4U,
    I9100_MALI_WD_EVT_HW_ERROR        = 5U,
    I9100_MALI_WD_EVT_RESET_FAILED    = 6U
};

/* =========================================================================
 * Abstract MMIO Callback Interface (Zero Direct Hardware Access)
 * ========================================================================= */
struct i9100_mali_wd_io {
    void *cookie;
    mali_wd_u32_t (*read32)(void *cookie, mali_wd_u32_t offset);
    void (*write32)(void *cookie, mali_wd_u32_t offset, mali_wd_u32_t value);
    void (*delay_us)(void *cookie, mali_wd_u32_t us);
    void (*barrier)(void *cookie);
};

/* =========================================================================
 * Configuration, Telemetry & State Structures
 * ========================================================================= */
struct i9100_mali_wd_config {
    mali_wd_u64_t timeout_ticks;      /* Per-job watchdog deadline window */
    mali_wd_u32_t max_ctx_faults;     /* Consecutive faults before quarantine */
    mali_wd_u32_t heal_clean_frames;  /* Clean frames to exit safe-copy degrade */
    mali_wd_u32_t reset_poll_limit;   /* Poll iterations for RESET_COMPLETED */
    mali_wd_u32_t safe_empty_pd_pa;   /* Optional 4 KiB-aligned empty PD PA */
    mali_wd_u32_t fb_va[2];           /* FB0/FB1 GPU VAs (defaults 0x0980/0x09A0) */
};

struct i9100_mali_mmu_fault_record {
    mali_wd_u32_t core_mask;          /* Bitmask of faulting MMUs (bits 0..4) */
    mali_wd_u32_t primary_core;       /* Lowest faulting core index (0..4) */
    mali_wd_u32_t fault_va;           /* MMU_PAGE_FAULT_ADDR */
    mali_wd_u32_t raw_status;         /* MMU_STATUS snapshot */
    mali_wd_u32_t raw_intstat;        /* MMU_INT_RAWSTAT snapshot */
    mali_wd_u32_t ctx_id;             /* Offending app context ID */
    mali_wd_u32_t job_id;             /* Offending job ID */
    mali_wd_u8_t  paging_active;      /* MMU_STATUS bit 0 */
    mali_wd_u8_t  fault_active;       /* MMU_STATUS bit 1 */
    mali_wd_u8_t  stall_active;       /* MMU_STATUS bit 2 */
    mali_wd_u8_t  is_write_fault;     /* MMU_STATUS bit 5 (0=R, 1=W) */
    mali_wd_u8_t  bus_error;          /* MMU_INT_RAWSTAT bit 1 */
    mali_wd_u8_t  bus_id;             /* MMU_STATUS bits 10:6 */
    mali_wd_u16_t reserved;
};

struct i9100_mali_ctx_slot {
    mali_wd_u32_t in_use;
    mali_wd_u32_t ctx_id;
    mali_wd_u32_t consecutive_faults;
    mali_wd_u32_t total_faults;
    mali_wd_u32_t total_clean_jobs;
    mali_wd_u8_t  quarantined;
    mali_wd_u8_t  reserved[3];
};

struct i9100_mali_wd_job {
    mali_wd_u32_t active;
    mali_wd_u32_t job_id;
    mali_wd_u32_t ctx_id;
    mali_wd_u32_t core_mask;          /* Active cores for this job */
    mali_wd_u32_t completed_mask;     /* Cores that reported completion */
    mali_wd_u32_t target_fb_idx;      /* 0 = FB0, 1 = FB1 */
    mali_wd_u32_t last_faulted;       /* 1 if last finished job faulted/hung */
    mali_wd_u32_t wb0_verified;       /* 1 if WB[0] verified on completion */
    mali_wd_u64_t start_tick;
    mali_wd_u64_t deadline_tick;
};

struct i9100_mali_flip_fence {
    mali_wd_u32_t scanout_fb_idx;     /* Last known-good FIMD scanout buffer */
    mali_wd_u32_t pending_fb_idx;     /* Target back-buffer for current job */
    mali_wd_u32_t flip_pending;       /* 1 while awaiting WB[0] + flip decision */
    mali_wd_u32_t safe_copy_degraded; /* 1 = degraded to CPU safe-copy path */
    mali_wd_u32_t clean_frame_streak; /* Consecutive clean frames while degraded */
    mali_wd_u32_t heal_threshold;     /* Clean frames required to auto-heal */
    mali_wd_u32_t flips_committed;
    mali_wd_u32_t flips_suppressed;
    mali_wd_u32_t degrade_transitions;
    mali_wd_u32_t heal_transitions;
};

struct i9100_mali_wd_stats {
    mali_wd_u32_t jobs_submitted;
    mali_wd_u32_t jobs_completed;
    mali_wd_u32_t jobs_rejected_quarantine;
    mali_wd_u32_t gp_hangs;
    mali_wd_u32_t pp_hangs[I9100_MALI_WD_NUM_PP];
    mali_wd_u32_t soft_resets;
    mali_wd_u32_t hard_reset_fallbacks;
    mali_wd_u32_t reset_failures;
    mali_wd_u32_t mmu_zaps;
    mali_wd_u32_t total_mmu_faults;
    mali_wd_u32_t contexts_quarantined;
};

struct i9100_mali_wd_poll_result {
    mali_wd_u32_t event;              /* I9100_MALI_WD_EVT_* */
    mali_wd_u32_t hung_core_mask;     /* Cores that hung or errored */
    mali_wd_u32_t fault_core_mask;    /* Cores whose MMU faulted */
    mali_wd_u32_t ctx_quarantined;    /* 1 if this event quarantined ctx_id */
    mali_wd_u32_t flip_allowed;       /* 1 if FIMD ping-pong flip committed */
    mali_wd_u32_t scanout_fb_idx;     /* Active FIMD scanout buffer (0 or 1) */
    mali_wd_u32_t safe_copy_degraded; /* Current safe-copy degrade state */
};

struct i9100_mali_watchdog {
    struct i9100_mali_wd_io            io;
    struct i9100_mali_wd_config        cfg;
    struct i9100_mali_wd_job           job;
    struct i9100_mali_flip_fence       flip;
    struct i9100_mali_wd_stats         stats;
    struct i9100_mali_ctx_slot         ctxs[I9100_MALI_WD_MAX_CTXS];
    struct i9100_mali_mmu_fault_record fault_ring[I9100_MALI_WD_FAULT_RING_SIZE];
    mali_wd_u32_t                      fault_ring_head;
    mali_wd_u32_t                      fault_ring_count;
    mali_wd_u32_t                      initialized;
};

/* =========================================================================
 * Public API
 * ========================================================================= */

/* Initialize watchdog, MMU fault tracker, and FIMD flip fence (zero MMIO). */
mali_wd_s32_t i9100_mali_wd_init(struct i9100_mali_watchdog *wd,
                                 const struct i9100_mali_wd_io *io,
                                 const struct i9100_mali_wd_config *cfg);

/* Begin tracking a GPU job on core_mask targeting FB0 (0) or FB1 (1).
 * Rejects quarantined contexts with I9100_MALI_WD_ERR_CTX_QUARANTINED. */
mali_wd_s32_t i9100_mali_wd_job_begin(struct i9100_mali_watchdog *wd,
                                      mali_wd_u32_t job_id,
                                      mali_wd_u32_t ctx_id,
                                      mali_wd_u32_t core_mask,
                                      mali_wd_u32_t target_fb_idx,
                                      mali_wd_u64_t now_tick);

/* Poll active job for completion, MMU faults, HW errors, or deadline timeout.
 * Performs zero MMIO reads/writes when no job is active. */
mali_wd_s32_t i9100_mali_wd_poll(struct i9100_mali_watchdog *wd,
                                 mali_wd_u64_t now_tick,
                                 struct i9100_mali_wd_poll_result *out_res);

/* Decode a raw MMU_STATUS + MMU_INT_RAWSTAT + MMU_PAGE_FAULT_ADDR tuple. */
void i9100_mali_wd_decode_mmu_fault(mali_wd_u32_t core_idx,
                                    mali_wd_u32_t raw_status,
                                    mali_wd_u32_t raw_intstat,
                                    mali_wd_u32_t fault_va,
                                    mali_wd_u32_t ctx_id,
                                    mali_wd_u32_t job_id,
                                    struct i9100_mali_mmu_fault_record *out);

/* Execute verified Utgard soft-reset (with hard-reset fallback) + IRQ clear
 * + MMU_CMD_ZAP_CACHE + L2 flush on the specified core_mask. */
mali_wd_s32_t i9100_mali_wd_reset_cores(struct i9100_mali_watchdog *wd,
                                        mali_wd_u32_t core_mask);

/* Query / manage per-context quarantine state. */
mali_wd_s32_t i9100_mali_wd_ctx_is_quarantined(const struct i9100_mali_watchdog *wd,
                                               mali_wd_u32_t ctx_id);
mali_wd_s32_t i9100_mali_wd_ctx_unquarantine(struct i9100_mali_watchdog *wd,
                                             mali_wd_u32_t ctx_id);

/* Read most recent MMU fault record (0 = newest, 1 = second newest, ...). */
mali_wd_s32_t i9100_mali_wd_get_fault_record(const struct i9100_mali_watchdog *wd,
                                             mali_wd_u32_t age_index,
                                             struct i9100_mali_mmu_fault_record *out);

/* Query current FIMD scanout buffer index and safe-copy degrade state. */
mali_wd_u32_t i9100_mali_wd_get_scanout_fb(const struct i9100_mali_watchdog *wd);
mali_wd_u32_t i9100_mali_wd_is_safe_copy_degraded(const struct i9100_mali_watchdog *wd);

#ifdef __cplusplus
}
#endif

#endif /* I9100_MALI_WATCHDOG_H */
