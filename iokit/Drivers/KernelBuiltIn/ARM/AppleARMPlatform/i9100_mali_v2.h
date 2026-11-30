#ifndef I9100_MALI_V2_H
#define I9100_MALI_V2_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Mali-400 MP4 (Utgard) v2 offline-verified core for GT-I9100 (Exynos 4210).
 * Pure freestanding C99: zero XNU/Darwin headers required in core logic so it
 * can be verified under host ASan/UBSan and linked cleanly into AppleARMPlatform.
 *
 * Hardware references:
 * - Linux drivers/gpu/drm/lima/lima_regs.h, lima_mmu.c, lima_vm.c, lima_sched.c
 * - Mesa src/gallium/drivers/lima/lima_gpu.h, lima_job.c, genxml/common.xml
 * - Existing verified GT-I9100 GPU31 bringup: i9100_mali.c
 */

#define I9100_MALI_PAGE_SIZE        4096U
#define I9100_MALI_PAGE_SHIFT       12U
#define I9100_MALI_PD_SHIFT         22U
#define I9100_MALI_PT_ENTRIES       1024U
#define I9100_MALI_MAX_PP           4U
#define I9100_MALI_MAX_MMU          5U
#define I9100_MALI_PLB_BLK_SIZE     512U
#define I9100_MALI_PLB_MAX_BLK      512U
#define I9100_MALI_MAX_WIDTH        2048U
#define I9100_MALI_MAX_HEIGHT       2048U

/* Mali-400 Utgard MMU page-table flags (lima_regs.h) */
#define I9100_MALI_VM_PRESENT         (1U << 0)
#define I9100_MALI_VM_READ            (1U << 1)
#define I9100_MALI_VM_WRITE           (1U << 2)
#define I9100_MALI_VM_OVERRIDE_CACHE  (1U << 3)
#define I9100_MALI_VM_WRITE_CACHEABLE (1U << 4)
#define I9100_MALI_VM_WRITE_ALLOCATE  (1U << 5)
#define I9100_MALI_VM_WRITE_BUFFER    (1U << 6)
#define I9100_MALI_VM_READ_CACHEABLE  (1U << 7)
#define I9100_MALI_VM_READ_ALLOCATE   (1U << 8)
#define I9100_MALI_VM_FLAG_MASK       0x1FFU

#define I9100_MALI_VM_RO_UNCACHED     (I9100_MALI_VM_PRESENT | I9100_MALI_VM_READ)
#define I9100_MALI_VM_RW_UNCACHED     (I9100_MALI_VM_PRESENT | I9100_MALI_VM_READ | I9100_MALI_VM_WRITE)
#define I9100_MALI_VM_RW_CACHED       (I9100_MALI_VM_RW_UNCACHED | I9100_MALI_VM_OVERRIDE_CACHE | \
                                       I9100_MALI_VM_WRITE_CACHEABLE | I9100_MALI_VM_WRITE_BUFFER | \
                                       I9100_MALI_VM_READ_CACHEABLE | I9100_MALI_VM_READ_ALLOCATE)

/* Mali-400 MMU registers & commands (lima_regs.h) */
#define I9100_MALI_MMU_DTE_ADDR        0x0000U
#define I9100_MALI_MMU_STATUS          0x0004U
#define I9100_MALI_MMU_COMMAND         0x0008U
#define I9100_MALI_MMU_PAGE_FAULT_ADDR 0x000CU
#define I9100_MALI_MMU_ZAP_ONE_LINE    0x0010U
#define I9100_MALI_MMU_INT_RAWSTAT     0x0014U
#define I9100_MALI_MMU_INT_CLEAR       0x0018U
#define I9100_MALI_MMU_INT_MASK        0x001CU
#define I9100_MALI_MMU_INT_STATUS      0x0020U

#define I9100_MALI_MMU_CMD_ENABLE_PAGING  0U
#define I9100_MALI_MMU_CMD_DISABLE_PAGING 1U
#define I9100_MALI_MMU_CMD_ENABLE_STALL   2U
#define I9100_MALI_MMU_CMD_DISABLE_STALL  3U
#define I9100_MALI_MMU_CMD_ZAP_CACHE      4U
#define I9100_MALI_MMU_CMD_FAULT_DONE     5U
#define I9100_MALI_MMU_CMD_HARD_RESET     6U

#define I9100_MALI_MMU_STAT_PAGING_ENABLED (1U << 0)
#define I9100_MALI_MMU_STAT_FAULT_ACTIVE   (1U << 1)
#define I9100_MALI_MMU_STAT_STALL_ACTIVE   (1U << 2)

/* L2 cache register offsets */
#define I9100_MALI_L2_STATUS           0x1008U
#define I9100_MALI_L2_COMMAND          0x1010U
#define I9100_MALI_L2_CLEAR_ALL        (1U << 0)

/* MMU / BO / Frame error codes */
enum {
    I9100_MALI_OK                 = 0,
    I9100_MALI_ERR_INVAL          = -1,
    I9100_MALI_ERR_NOMEM          = -2,
    I9100_MALI_ERR_OVERLAP        = -3,
    I9100_MALI_ERR_NOT_FOUND      = -4,
    I9100_MALI_ERR_BUSY           = -5,
    I9100_MALI_ERR_QUARANTINED    = -6,
    I9100_MALI_ERR_L2_TIMEOUT     = -10,
    I9100_MALI_ERR_MMU_TIMEOUT    = -9,
    I9100_MALI_ERR_MMU_FAULT      = -11,
};

/* Minimal MMIO callback interface (matches i9100_mali_io GPU region) */
struct i9100_mali_gpu_io {
    void *cookie;
    uint32_t (*read)(void *cookie, unsigned offset);
    void (*write)(void *cookie, unsigned offset, uint32_t value);
    void (*delay_us)(void *cookie, unsigned us);
    void (*barrier)(void *cookie);
};

/* 2-level MMU page-table pool (caller provides wired Normal-NC pages) */
#define I9100_MALI_MAX_PT_SLOTS 32U

struct i9100_mali_pt_slot {
    volatile uint32_t *cpu;
    uint32_t pa;
    uint16_t pde_index; /* 0..1023 */
    uint16_t mapped_pages;
    uint8_t in_use;
};

struct i9100_mali_vm {
    volatile uint32_t *pd_cpu; /* 4 KiB page directory */
    uint32_t pd_pa;            /* 4 KiB aligned 32-bit PA */
    struct i9100_mali_pt_slot pt_pool[I9100_MALI_MAX_PT_SLOTS];
    uint32_t pt_pool_count;
    uint32_t total_mapped_pages;
};

int i9100_mali_vm_init(struct i9100_mali_vm *vm,
                       volatile uint32_t *pd_cpu, uint32_t pd_pa,
                       volatile uint32_t *const *pt_cpus, const uint32_t *pt_pas,
                       uint32_t pt_count);
int i9100_mali_vm_map_pages(struct i9100_mali_vm *vm, uint32_t va,
                            const uint32_t *page_pas, uint32_t page_count,
                            uint32_t flags);
int i9100_mali_vm_unmap_pages(struct i9100_mali_vm *vm, uint32_t va,
                              uint32_t page_count);
int i9100_mali_vm_translate(const struct i9100_mali_vm *vm, uint32_t va,
                            uint32_t *out_pa, uint32_t *out_flags);

/* Hardware L2 flush + 5xMMU switch/zap/fault recovery */
int i9100_mali_hw_l2_flush(const struct i9100_mali_gpu_io *io);
int i9100_mali_hw_mmu_init_all(const struct i9100_mali_gpu_io *io, uint32_t pd_pa);
int i9100_mali_hw_mmu_switch_all(const struct i9100_mali_gpu_io *io, uint32_t pd_pa);
unsigned i9100_mali_hw_mmu_fault_mask(const struct i9100_mali_gpu_io *io,
                                      uint32_t fault_addrs[I9100_MALI_MAX_MMU]);
int i9100_mali_hw_mmu_recover_all(const struct i9100_mali_gpu_io *io, uint32_t empty_pd_pa);

/* Framebuffer tile geometry & PLBU/PP frame builder */
struct i9100_mali_fb_info {
    uint32_t width;
    uint32_t height;
    uint32_t stride;      /* bytes per row (must be multiple of 8, >= width*4) */
    uint32_t tiled_w;     /* ceil(width / 16) */
    uint32_t tiled_h;     /* ceil(height / 16) */
    uint32_t shift_w;
    uint32_t shift_h;
    uint32_t shift_min;
    uint32_t block_w;
    uint32_t block_h;
    uint32_t block_num;   /* block_w * block_h */
    uint32_t plb_bytes;   /* block_num * 512 */
    uint32_t gp_stream_bytes; /* block_num * 4 */
};

int i9100_mali_calc_fb_info(uint32_t width, uint32_t height, uint32_t stride,
                            uint32_t plb_max_blk, struct i9100_mali_fb_info *out);

uint32_t i9100_mali_pp_stream_size(uint32_t num_pp, uint32_t tiled_w, uint32_t tiled_h,
                                   uint32_t offsets[I9100_MALI_MAX_PP]);

int i9100_mali_build_pp_streams(const struct i9100_mali_fb_info *fb,
                                uint32_t num_pp, uint32_t plb_va,
                                uint32_t *stream_buf, uint32_t buf_bytes,
                                uint32_t out_offsets[I9100_MALI_MAX_PP],
                                uint32_t out_word_counts[I9100_MALI_MAX_PP]);

int i9100_mali_build_plbu_head(const struct i9100_mali_fb_info *fb,
                               uint32_t gp_stream_va,
                               uint32_t *out_words, uint32_t max_words,
                               uint32_t *out_count);

int i9100_mali_pack_pp_frame(const struct i9100_mali_fb_info *fb,
                             uint32_t pp_stream_va, uint32_t clear_rsw_va,
                             uint32_t stack_va, uint32_t stack_size,
                             uint32_t clear_bgra, uint32_t target_va,
                             uint32_t frame_reg[23], uint32_t wb0_reg[12]);

/* BO handle & fence submission tracker (with STOP_BUS quarantine safety) */
#define I9100_MALI_MAX_BOS      64U
#define I9100_MALI_MAX_JOB_BOS  16U

struct i9100_mali_bo_entry {
    uint32_t handle;
    uint32_t gpu_va;
    uint32_t page_count;
    uint32_t flags;
    uint32_t ref_count;       /* 1 = user owns; +1 per in-flight job */
    uint8_t  user_released;   /* deferred free waiting for ref_count == 0 */
    uint8_t  quarantined;     /* permanently pinned after unconfirmed STOP_BUS */
    uint8_t  in_use;
};

struct i9100_mali_job_record {
    uint64_t fence_seq;
    uint32_t bo_handles[I9100_MALI_MAX_JOB_BOS];
    uint32_t bo_count;
    uint8_t  active;
};

#define I9100_MALI_MAX_INFLIGHT 8U

struct i9100_mali_bo_table {
    struct i9100_mali_bo_entry bos[I9100_MALI_MAX_BOS];
    struct i9100_mali_job_record jobs[I9100_MALI_MAX_INFLIGHT];
    uint32_t next_handle;
    uint64_t next_fence;
    uint64_t completed_fence;
    uint8_t  quarantined;
};

void i9100_mali_bo_table_init(struct i9100_mali_bo_table *t);
int i9100_mali_bo_register(struct i9100_mali_bo_table *t, struct i9100_mali_vm *vm,
                           uint32_t gpu_va, const uint32_t *page_pas,
                           uint32_t page_count, uint32_t flags,
                           uint32_t *out_handle);
int i9100_mali_bo_release(struct i9100_mali_bo_table *t, struct i9100_mali_vm *vm,
                          uint32_t handle, int *out_freed_now);
int i9100_mali_job_begin(struct i9100_mali_bo_table *t,
                         const uint32_t *bo_handles, uint32_t bo_count,
                         uint64_t *out_fence);
int i9100_mali_job_complete(struct i9100_mali_bo_table *t, struct i9100_mali_vm *vm,
                            uint64_t fence_seq, int stop_bus_failed,
                            uint32_t *out_freed_count);

#ifdef __cplusplus
}
#endif

#endif /* I9100_MALI_V2_H */
