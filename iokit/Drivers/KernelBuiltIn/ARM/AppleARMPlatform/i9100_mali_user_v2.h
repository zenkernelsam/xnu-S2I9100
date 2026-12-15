/*
 * i9100_mali_user_v2.h
 *
 * Pure standalone C99 ABI v2 wire protocol for IOS7I9100Mali
 * (Galaxy S2 GT-I9100 / Exynos 4210 / Mali-400 MP4).
 *
 * Zero XNU / kernel header dependencies.
 * All structures are versioned, pointer-free, naturally aligned,
 * and fixed-size across 32-bit ARMv7 and 64-bit hosts.
 */

#ifndef I9100_MALI_USER_V2_H
#define I9100_MALI_USER_V2_H

#if !defined(KERNEL) && !defined(XNU_KERNEL_PRIVATE)
#include <stddef.h>
#endif
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Compile-time static assertion (pure C99, no C11 _Static_assert required)
 * ========================================================================= */
#define I9100_MALI_V2_STATIC_ASSERT(name, cond) \
    typedef char i9100_mali_v2_static_assert_##name[(cond) ? 1 : -1]

/* =========================================================================
 * Selectors & ABI Versions
 * ========================================================================= */
#define I9100_MALI_ABI_V2_VERSION          2u

/* Selector 0 is strictly reserved for ABI v1 (i9100_mali_user.h, untouched) */
#define I9100_MALI_SELECTOR_V1_LEGACY      0u
#define I9100_MALI_V1_REQ_BYTES            32u
#define I9100_MALI_V1_REP_BYTES            1040u

/* ABI v2 selectors */
#define I9100_MALI_SELECTOR_BO_OP          1u
#define I9100_MALI_SELECTOR_SUBMIT_BATCH   2u
#define I9100_MALI_SELECTOR_QUERY_FENCE    3u
/* Phase G1 / Wave 37B extension selector */
#define I9100_MALI_SELECTOR_BIND_SCANOUT   4u
/* Wave 42A lightweight zero-side-effect GL entrypoint probe selector */
#define I9100_MALI_SELECTOR_GL_PROBE       5u
/* Wave 104A lightweight ES2 quad geometry rejection-reason diagnostic selector */
#define I9100_MALI_SELECTOR_GEOM_DIAG      6u
/* Wave 106A CPU-texel BGRA8888 upload selector for non-IOSurface BO_OP_CREATE BOs */
#define I9100_MALI_SELECTOR_BO_UPLOAD      7u
/* Wave 121A dropped/skipped draw & shader uniform telemetry selector */
#define I9100_MALI_SELECTOR_DROP_DIAG      8u

/* GL probe entrypoint flag bits */
#define I9100_MALI_GL_PROBE_INIT_LIB       (1u << 0)
#define I9100_MALI_GL_PROBE_CREATE_DEV     (1u << 1)
#define I9100_MALI_GL_PROBE_CREATE_CTX     (1u << 2)
#define I9100_MALI_GL_PROBE_LOAD_TEX       (1u << 3)
#define I9100_MALI_GL_PROBE_LOAD_FB        (1u << 4)
#define I9100_MALI_GL_PROBE_SET_707        (1u << 5)
#define I9100_MALI_GL_PROBE_SET_910        (1u << 6)
#define I9100_MALI_GL_PROBE_FLUSH          (1u << 7)
#define I9100_MALI_GL_PROBE_DRAW           (1u << 8)
#define I9100_MALI_GL_PROBE_TEX_IOSURF     (1u << 9)
#define I9100_MALI_GL_PROBE_SET_OTHER      (1u << 10)

/* =========================================================================
 * Wire Limits & Alignment Constraints
 * ========================================================================= */
#define I9100_MALI_V2_MIN_DIM              1u
#define I9100_MALI_V2_MAX_DIM              2048u
#define I9100_MALI_V2_BGRA8888_BPP         4u
#define I9100_MALI_V2_STRIDE_ALIGN_8       8u
#define I9100_MALI_V2_STRIDE_ALIGN_64      64u
#define I9100_MALI_V2_BO_MAX_BYTES         (16u * 1024u * 1024u) /* 16 MiB */
#define I9100_MALI_V2_MAX_QUADS            31u
#define I9100_MALI_V2_MAX_WAIT_MS          5000u

/* =========================================================================
 * Status Codes (wire-stable signed 32-bit integers)
 * ========================================================================= */
typedef enum i9100_mali_v2_status {
    I9100_MALI_V2_OK                   = 0,
    I9100_MALI_V2_ERR_NULL_PTR         = -1,
    I9100_MALI_V2_ERR_BAD_VERSION      = -2,
    I9100_MALI_V2_ERR_BAD_OP           = -3,
    I9100_MALI_V2_ERR_BAD_TYPE         = -4,
    I9100_MALI_V2_ERR_BAD_FLAGS        = -5,
    I9100_MALI_V2_ERR_NONZERO_RESERVED = -6,
    I9100_MALI_V2_ERR_BAD_HANDLE       = -7,
    I9100_MALI_V2_ERR_BAD_DIM          = -8,
    I9100_MALI_V2_ERR_BAD_STRIDE       = -9,
    I9100_MALI_V2_ERR_OVERFLOW         = -10,
    I9100_MALI_V2_ERR_TOO_LARGE        = -11,
    I9100_MALI_V2_ERR_BAD_SIZE         = -12,
    I9100_MALI_V2_ERR_BAD_QUAD_COUNT   = -13,
    I9100_MALI_V2_ERR_BAD_RECT         = -14,
    I9100_MALI_V2_ERR_BAD_BLEND        = -15,
    I9100_MALI_V2_ERR_NONZERO_TAIL     = -16,
    I9100_MALI_V2_ERR_BAD_TIMEOUT      = -17,
    I9100_MALI_V2_ERR_QUARANTINED      = -18,
    I9100_MALI_V2_ERR_SUSPENDED        = -19,
    I9100_MALI_V2_ERR_TIMEOUT          = -20,
    I9100_MALI_V2_ERR_HW_FAIL          = -21,
    I9100_MALI_V2_ERR_BAD_SURFACE_ID   = -22
} i9100_mali_v2_status_t;

/* =========================================================================
 * Common Primitives
 * ========================================================================= */
typedef struct i9100_mali_v2_rect {
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
} i9100_mali_v2_rect_t;

I9100_MALI_V2_STATIC_ASSERT(rect_size, sizeof(i9100_mali_v2_rect_t) == 16u);

/* =========================================================================
 * Selector 1: BO_CREATE / BO_DESTROY / BO_IMPORT_IOSURFACE
 * ========================================================================= */
#define I9100_MALI_BO_OP_CREATE            1u
#define I9100_MALI_BO_OP_DESTROY           2u
#define I9100_MALI_BO_OP_IMPORT_IOSURFACE  3u  /* bo_handle carries IOSurfaceID */
#define I9100_MALI_SURFACE_ID_ACTIVE_SCANOUT 0xFFFFFFFFu

#define I9100_MALI_BO_TYPE_LINEAR_BGRA8888 1u
#define I9100_MALI_BO_TYPE_GENERIC_DATA    2u

#define I9100_MALI_BO_FLAG_CPU_MAPPABLE       (1u << 0)
#define I9100_MALI_BO_FLAG_STRIDE_64B         (1u << 1)
#define I9100_MALI_BO_FLAG_IOSURFACE_SCANOUT  (1u << 2)
#define I9100_MALI_BO_FLAG_VALID_MASK         (I9100_MALI_BO_FLAG_CPU_MAPPABLE | \
                                               I9100_MALI_BO_FLAG_STRIDE_64B)
#define I9100_MALI_BO_FLAG_IMPORT_VALID_MASK  (I9100_MALI_BO_FLAG_CPU_MAPPABLE | \
                                               I9100_MALI_BO_FLAG_STRIDE_64B | \
                                               I9100_MALI_BO_FLAG_IOSURFACE_SCANOUT)

typedef struct i9100_mali_v2_bo_req {
    uint32_t version;
    uint32_t op;
    uint32_t bo_type;
    uint32_t flags;
    uint32_t bo_handle;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint64_t size_bytes;
    uint64_t reserved0;
} i9100_mali_v2_bo_req_t;

typedef struct i9100_mali_v2_bo_reply {
    uint32_t version;
    int32_t  status;
    uint32_t bo_handle;
    uint32_t stride;
    uint64_t size_bytes;
    uint64_t reserved0;
} i9100_mali_v2_bo_reply_t;

I9100_MALI_V2_STATIC_ASSERT(bo_req_size,   sizeof(i9100_mali_v2_bo_req_t)   == 48u);
I9100_MALI_V2_STATIC_ASSERT(bo_reply_size, sizeof(i9100_mali_v2_bo_reply_t) == 32u);

/* =========================================================================
 * Selector 2: SUBMIT_QUAD_BATCH
 * ========================================================================= */
#define I9100_MALI_BATCH_FLAG_CLEAR        (1u << 0)
#define I9100_MALI_BATCH_FLAG_SCISSOR      (1u << 1)
#define I9100_MALI_BATCH_FLAG_VALID_MASK   (I9100_MALI_BATCH_FLAG_CLEAR | \
                                            I9100_MALI_BATCH_FLAG_SCISSOR)

#define I9100_MALI_BLEND_SRC_COPY          0u
#define I9100_MALI_BLEND_SRC_OVER          1u
#define I9100_MALI_BLEND_PREMUL_SRC_OVER   2u
#define I9100_MALI_BLEND_DST_IN            3u
#define I9100_MALI_BLEND_DST_OUT           4u
#define I9100_MALI_BLEND_SRC_IN            5u
#define I9100_MALI_BLEND_SRC_OVER_SEP_A    6u
#define I9100_MALI_BLEND_DST_OVER          7u
#define I9100_MALI_BLEND_ADDITIVE          8u
#define I9100_MALI_BLEND_SRC_ATOP          9u
#define I9100_MALI_BLEND_MULTIPLY         10u
#define I9100_MALI_BLEND_MAX               I9100_MALI_BLEND_MULTIPLY
/* Wave 128E: Optional hardware quad transform/wrap flags carried in blend_mode[11:8]
 * (zero ABI size change; bits [7:0] remain Porter-Duff blend mode 0..10). */
#define I9100_MALI_BLEND_MODE_MASK         0x000000FFu
#define I9100_MALI_QUAD_FLAG_FLIP_X        (1u << 8)
#define I9100_MALI_QUAD_FLAG_FLIP_Y        (1u << 9)
#define I9100_MALI_QUAD_FLAG_REPEAT_S      (1u << 10)
#define I9100_MALI_QUAD_FLAG_REPEAT_T      (1u << 11)
#define I9100_MALI_QUAD_FLAGS_MASK         0x00000F00u

typedef struct i9100_mali_v2_quad {
    uint32_t             src_bo_handle;
    uint32_t             blend_mode;
    uint32_t             reserved0;
    uint32_t             reserved1;
    i9100_mali_v2_rect_t src_rect;
    i9100_mali_v2_rect_t dst_rect;
} i9100_mali_v2_quad_t;

typedef struct i9100_mali_v2_submit_req {
    uint32_t             version;
    uint32_t             flags;
    uint32_t             dst_bo_handle;
    uint32_t             clear_bgra;
    i9100_mali_v2_rect_t scissor;
    uint32_t             quad_count;
    uint32_t             reserved0;
    i9100_mali_v2_quad_t quads[I9100_MALI_V2_MAX_QUADS];
} i9100_mali_v2_submit_req_t;

typedef struct i9100_mali_v2_submit_reply {
    uint32_t version;
    int32_t  status;
    uint64_t fence_seq;
    uint32_t pm_state;
    uint32_t reserved0;
} i9100_mali_v2_submit_reply_t;

I9100_MALI_V2_STATIC_ASSERT(quad_size,         sizeof(i9100_mali_v2_quad_t)         == 48u);
I9100_MALI_V2_STATIC_ASSERT(submit_req_size,   sizeof(i9100_mali_v2_submit_req_t)   == 1528u);
I9100_MALI_V2_STATIC_ASSERT(submit_reply_size, sizeof(i9100_mali_v2_submit_reply_t) == 24u);

/* =========================================================================
 * Selector 3: QUERY_FENCE
 * ========================================================================= */
#define I9100_MALI_FENCE_FLAG_WAIT         (1u << 0)
#define I9100_MALI_FENCE_FLAG_VALID_MASK   I9100_MALI_FENCE_FLAG_WAIT

typedef struct i9100_mali_v2_query_fence_req {
    uint32_t version;
    uint32_t flags;
    uint64_t fence_seq;
    uint32_t timeout_ms;
    uint32_t reserved0;
} i9100_mali_v2_query_fence_req_t;

typedef struct i9100_mali_v2_query_fence_reply {
    uint32_t version;
    int32_t  status;
    uint64_t completed_fence;
    uint32_t signaled;
    uint32_t pm_state;
    uint32_t quarantined;
    uint32_t error_count;
} i9100_mali_v2_query_fence_reply_t;

I9100_MALI_V2_STATIC_ASSERT(query_fence_req_size,   sizeof(i9100_mali_v2_query_fence_req_t)   == 24u);
I9100_MALI_V2_STATIC_ASSERT(query_fence_reply_size, sizeof(i9100_mali_v2_query_fence_reply_t) == 32u);

/* =========================================================================
 * Selector 4: BIND_SCANOUT (Phase G1 zero-copy display_zc bridge)
 * ========================================================================= */
#define I9100_MALI_BIND_SCANOUT_FLAG_NONCACHEABLE  (1u << 0)
#define I9100_MALI_BIND_SCANOUT_FLAG_VALID_MASK    I9100_MALI_BIND_SCANOUT_FLAG_NONCACHEABLE

typedef struct i9100_mali_v2_bind_scanout_req {
    uint32_t version;
    uint32_t flags;
    uint32_t surface_id;
    uint32_t dst_bo_handle;
    uint64_t acquire_fence;
    uint64_t reserved0;
} i9100_mali_v2_bind_scanout_req_t;

typedef struct i9100_mali_v2_bind_scanout_reply {
    uint32_t version;
    int32_t  status;
    uint64_t bound_phys;
    uint64_t reserved0;
} i9100_mali_v2_bind_scanout_reply_t;

I9100_MALI_V2_STATIC_ASSERT(bind_scanout_req_size,   sizeof(i9100_mali_v2_bind_scanout_req_t)   == 32u);
I9100_MALI_V2_STATIC_ASSERT(bind_scanout_reply_size, sizeof(i9100_mali_v2_bind_scanout_reply_t) == 24u);

/* =========================================================================
 * Inline Wire Validation Helpers
 * ========================================================================= */

static inline int i9100_mali_v2_rect_is_zero(const i9100_mali_v2_rect_t *r)
{
    return (r->x == 0u && r->y == 0u && r->w == 0u && r->h == 0u);
}

static inline int i9100_mali_v2_validate_rect(const i9100_mali_v2_rect_t *r)
{
    if (r == NULL) {
        return I9100_MALI_V2_ERR_NULL_PTR;
    }
    if (r->w < I9100_MALI_V2_MIN_DIM || r->w > I9100_MALI_V2_MAX_DIM) {
        return I9100_MALI_V2_ERR_BAD_RECT;
    }
    if (r->h < I9100_MALI_V2_MIN_DIM || r->h > I9100_MALI_V2_MAX_DIM) {
        return I9100_MALI_V2_ERR_BAD_RECT;
    }
    if (r->x > (I9100_MALI_V2_MAX_DIM - r->w)) {
        return I9100_MALI_V2_ERR_BAD_RECT;
    }
    if (r->y > (I9100_MALI_V2_MAX_DIM - r->h)) {
        return I9100_MALI_V2_ERR_BAD_RECT;
    }
    return I9100_MALI_V2_OK;
}

static inline int i9100_mali_v2_quad_is_zero(const i9100_mali_v2_quad_t *q)
{
    return (q->src_bo_handle == 0u &&
            q->blend_mode    == 0u &&
            q->reserved0     == 0u &&
            q->reserved1     == 0u &&
            i9100_mali_v2_rect_is_zero(&q->src_rect) &&
            i9100_mali_v2_rect_is_zero(&q->dst_rect));
}

static inline int i9100_mali_v2_validate_bo_req(const i9100_mali_v2_bo_req_t *req,
                                                uint64_t *out_resolved_bytes)
{
    if (req == NULL) {
        return I9100_MALI_V2_ERR_NULL_PTR;
    }
    if (req->version != I9100_MALI_ABI_V2_VERSION) {
        return I9100_MALI_V2_ERR_BAD_VERSION;
    }
    if (req->reserved0 != 0u) {
        return I9100_MALI_V2_ERR_NONZERO_RESERVED;
    }

    if (req->op == I9100_MALI_BO_OP_DESTROY) {
        if (req->bo_handle == 0u) {
            return I9100_MALI_V2_ERR_BAD_HANDLE;
        }
        if (req->bo_type != 0u || req->flags != 0u ||
            req->width != 0u || req->height != 0u ||
            req->stride != 0u || req->size_bytes != 0u) {
            return I9100_MALI_V2_ERR_NONZERO_RESERVED;
        }
        if (out_resolved_bytes != NULL) {
            *out_resolved_bytes = 0u;
        }
        return I9100_MALI_V2_OK;
    }

    if (req->op == I9100_MALI_BO_OP_IMPORT_IOSURFACE) {
        uint32_t align;
        uint32_t min_row_bytes;
        uint64_t surface_bytes;
        uint64_t final_bytes;

        if (req->bo_handle == 0u) {
            return I9100_MALI_V2_ERR_BAD_SURFACE_ID;
        }
        if (req->bo_type != I9100_MALI_BO_TYPE_LINEAR_BGRA8888) {
            return I9100_MALI_V2_ERR_BAD_TYPE;
        }
        if ((req->flags & ~I9100_MALI_BO_FLAG_IMPORT_VALID_MASK) != 0u) {
            return I9100_MALI_V2_ERR_BAD_FLAGS;
        }
        if (req->width < I9100_MALI_V2_MIN_DIM || req->width > I9100_MALI_V2_MAX_DIM ||
            req->height < I9100_MALI_V2_MIN_DIM || req->height > I9100_MALI_V2_MAX_DIM) {
            return I9100_MALI_V2_ERR_BAD_DIM;
        }
        align = ((req->flags & I9100_MALI_BO_FLAG_STRIDE_64B) != 0u)
                    ? I9100_MALI_V2_STRIDE_ALIGN_64
                    : I9100_MALI_V2_STRIDE_ALIGN_8;
        min_row_bytes = req->width * I9100_MALI_V2_BGRA8888_BPP;
        if (req->stride == 0u || (req->stride & (align - 1u)) != 0u ||
            req->stride < min_row_bytes) {
            return I9100_MALI_V2_ERR_BAD_STRIDE;
        }
        surface_bytes = (uint64_t)req->stride * (uint64_t)req->height;
        if (surface_bytes > (uint64_t)I9100_MALI_V2_BO_MAX_BYTES) {
            return I9100_MALI_V2_ERR_TOO_LARGE;
        }
        if (req->size_bytes == 0u) {
            final_bytes = surface_bytes;
        } else if (req->size_bytes < surface_bytes ||
                   req->size_bytes > (uint64_t)I9100_MALI_V2_BO_MAX_BYTES) {
            return I9100_MALI_V2_ERR_BAD_SIZE;
        } else {
            final_bytes = req->size_bytes;
        }
        if (out_resolved_bytes != NULL) {
            *out_resolved_bytes = final_bytes;
        }
        return I9100_MALI_V2_OK;
    }

    if (req->op != I9100_MALI_BO_OP_CREATE) {
        return I9100_MALI_V2_ERR_BAD_OP;
    }

    if (req->bo_handle != 0u) {
        return I9100_MALI_V2_ERR_BAD_HANDLE;
    }
    if ((req->flags & ~I9100_MALI_BO_FLAG_VALID_MASK) != 0u) {
        return I9100_MALI_V2_ERR_BAD_FLAGS;
    }

    if (req->bo_type == I9100_MALI_BO_TYPE_LINEAR_BGRA8888) {
        uint32_t align = ((req->flags & I9100_MALI_BO_FLAG_STRIDE_64B) != 0u)
                             ? I9100_MALI_V2_STRIDE_ALIGN_64
                             : I9100_MALI_V2_STRIDE_ALIGN_8;
        uint32_t min_row_bytes;
        uint64_t surface_bytes;
        uint64_t final_bytes;

        if (req->width < I9100_MALI_V2_MIN_DIM ||
            req->width > I9100_MALI_V2_MAX_DIM ||
            req->height < I9100_MALI_V2_MIN_DIM ||
            req->height > I9100_MALI_V2_MAX_DIM) {
            return I9100_MALI_V2_ERR_BAD_DIM;
        }

        min_row_bytes = req->width * I9100_MALI_V2_BGRA8888_BPP;
        if (req->stride == 0u ||
            (req->stride & (align - 1u)) != 0u ||
            req->stride < min_row_bytes) {
            return I9100_MALI_V2_ERR_BAD_STRIDE;
        }

        if (req->stride > (0xFFFFFFFFu / req->height)) {
            return I9100_MALI_V2_ERR_OVERFLOW;
        }
        surface_bytes = (uint64_t)req->stride * (uint64_t)req->height;
        if (surface_bytes > (uint64_t)I9100_MALI_V2_BO_MAX_BYTES) {
            return I9100_MALI_V2_ERR_TOO_LARGE;
        }

        if (req->size_bytes == 0u) {
            final_bytes = surface_bytes;
        } else {
            if (req->size_bytes < surface_bytes) {
                return I9100_MALI_V2_ERR_BAD_SIZE;
            }
            if (req->size_bytes > (uint64_t)I9100_MALI_V2_BO_MAX_BYTES) {
                return I9100_MALI_V2_ERR_TOO_LARGE;
            }
            if ((req->size_bytes & (uint64_t)(align - 1u)) != 0u) {
                return I9100_MALI_V2_ERR_BAD_SIZE;
            }
            final_bytes = req->size_bytes;
        }

        if (out_resolved_bytes != NULL) {
            *out_resolved_bytes = final_bytes;
        }
        return I9100_MALI_V2_OK;
    }

    if (req->bo_type == I9100_MALI_BO_TYPE_GENERIC_DATA) {
        if ((req->flags & I9100_MALI_BO_FLAG_STRIDE_64B) != 0u) {
            return I9100_MALI_V2_ERR_BAD_FLAGS;
        }
        if (req->width != 0u || req->height != 0u || req->stride != 0u) {
            return I9100_MALI_V2_ERR_NONZERO_RESERVED;
        }
        if (req->size_bytes == 0u) {
            return I9100_MALI_V2_ERR_BAD_SIZE;
        }
        if (req->size_bytes > (uint64_t)I9100_MALI_V2_BO_MAX_BYTES) {
            return I9100_MALI_V2_ERR_TOO_LARGE;
        }
        if (out_resolved_bytes != NULL) {
            *out_resolved_bytes = req->size_bytes;
        }
        return I9100_MALI_V2_OK;
    }

    return I9100_MALI_V2_ERR_BAD_TYPE;
}

static inline int i9100_mali_v2_validate_submit_req(const i9100_mali_v2_submit_req_t *req)
{
    uint32_t i;

    if (req == NULL) {
        return I9100_MALI_V2_ERR_NULL_PTR;
    }
    if (req->version != I9100_MALI_ABI_V2_VERSION) {
        return I9100_MALI_V2_ERR_BAD_VERSION;
    }
    if ((req->flags & ~I9100_MALI_BATCH_FLAG_VALID_MASK) != 0u) {
        return I9100_MALI_V2_ERR_BAD_FLAGS;
    }
    if (req->reserved0 != 0u) {
        return I9100_MALI_V2_ERR_NONZERO_RESERVED;
    }
    if (req->dst_bo_handle == 0u) {
        return I9100_MALI_V2_ERR_BAD_HANDLE;
    }
    if ((req->flags & I9100_MALI_BATCH_FLAG_CLEAR) == 0u && req->clear_bgra != 0u) {
        return I9100_MALI_V2_ERR_NONZERO_RESERVED;
    }

    if ((req->flags & I9100_MALI_BATCH_FLAG_SCISSOR) != 0u) {
        int rc = i9100_mali_v2_validate_rect(&req->scissor);
        if (rc != I9100_MALI_V2_OK) {
            return rc;
        }
    } else {
        if (!i9100_mali_v2_rect_is_zero(&req->scissor)) {
            return I9100_MALI_V2_ERR_NONZERO_RESERVED;
        }
    }

    if (req->quad_count > I9100_MALI_V2_MAX_QUADS) {
        return I9100_MALI_V2_ERR_BAD_QUAD_COUNT;
    }
    if (req->quad_count == 0u && (req->flags & I9100_MALI_BATCH_FLAG_CLEAR) == 0u) {
        return I9100_MALI_V2_ERR_BAD_QUAD_COUNT;
    }

    for (i = 0u; i < req->quad_count; ++i) {
        const i9100_mali_v2_quad_t *q = &req->quads[i];
        int rc;

        if (q->src_bo_handle == 0u) {
            return I9100_MALI_V2_ERR_BAD_HANDLE;
        }
        if ((q->blend_mode & I9100_MALI_BLEND_MODE_MASK) > I9100_MALI_BLEND_MAX ||
            (q->blend_mode & ~(I9100_MALI_BLEND_MODE_MASK | I9100_MALI_QUAD_FLAGS_MASK)) != 0u) {
            return I9100_MALI_V2_ERR_BAD_BLEND;
        }
        if (q->reserved0 != 0u || q->reserved1 != 0u) {
            return I9100_MALI_V2_ERR_NONZERO_RESERVED;
        }
        rc = i9100_mali_v2_validate_rect(&q->src_rect);
        if (rc != I9100_MALI_V2_OK) {
            return rc;
        }
        rc = i9100_mali_v2_validate_rect(&q->dst_rect);
        if (rc != I9100_MALI_V2_OK) {
            return rc;
        }
    }

    for (i = req->quad_count; i < I9100_MALI_V2_MAX_QUADS; ++i) {
        if (!i9100_mali_v2_quad_is_zero(&req->quads[i])) {
            return I9100_MALI_V2_ERR_NONZERO_TAIL;
        }
    }

    return I9100_MALI_V2_OK;
}

static inline int i9100_mali_v2_validate_query_fence_req(
    const i9100_mali_v2_query_fence_req_t *req)
{
    if (req == NULL) {
        return I9100_MALI_V2_ERR_NULL_PTR;
    }
    if (req->version != I9100_MALI_ABI_V2_VERSION) {
        return I9100_MALI_V2_ERR_BAD_VERSION;
    }
    if ((req->flags & ~I9100_MALI_FENCE_FLAG_VALID_MASK) != 0u) {
        return I9100_MALI_V2_ERR_BAD_FLAGS;
    }
    if (req->reserved0 != 0u) {
        return I9100_MALI_V2_ERR_NONZERO_RESERVED;
    }
    if ((req->flags & I9100_MALI_FENCE_FLAG_WAIT) != 0u) {
        if (req->timeout_ms > I9100_MALI_V2_MAX_WAIT_MS) {
            return I9100_MALI_V2_ERR_BAD_TIMEOUT;
        }
    } else {
        if (req->timeout_ms != 0u) {
            return I9100_MALI_V2_ERR_BAD_TIMEOUT;
        }
    }
    return I9100_MALI_V2_OK;
}

static inline int i9100_mali_v2_validate_bind_scanout_req(
    const i9100_mali_v2_bind_scanout_req_t *req)
{
    if (req == NULL) {
        return I9100_MALI_V2_ERR_NULL_PTR;
    }
    if (req->version != I9100_MALI_ABI_V2_VERSION) {
        return I9100_MALI_V2_ERR_BAD_VERSION;
    }
    if ((req->flags & ~I9100_MALI_BIND_SCANOUT_FLAG_VALID_MASK) != 0u) {
        return I9100_MALI_V2_ERR_BAD_FLAGS;
    }
    if (req->surface_id == 0u) {
        return I9100_MALI_V2_ERR_BAD_SURFACE_ID;
    }
    if (req->dst_bo_handle == 0u) {
        return I9100_MALI_V2_ERR_BAD_HANDLE;
    }
    if (req->reserved0 != 0u) {
        return I9100_MALI_V2_ERR_NONZERO_RESERVED;
    }
    return I9100_MALI_V2_OK;
}

/* =========================================================================
 * Selector 5: GL_PROBE (Wave 42A zero-side-effect entrypoint telemetry)
 * ========================================================================= */
#define I9100_MALI_GL_PROBE_RECOVER_OK     (1u << 28)
#define I9100_MALI_GL_PROBE_RECOVER_FAIL   (1u << 29)
#define I9100_MALI_GL_PROBE_SKIP_NO_DST    (1u << 30)
#define I9100_MALI_GL_PROBE_SKIP_NOT_DIRTY (1u << 31)

typedef struct i9100_mali_v2_gl_probe_req {
    uint32_t version;
    uint32_t flags;
    uint32_t create_dev_hits;
    uint32_t create_ctx_hits;
    uint32_t load_tex_hits;
    uint32_t load_fb_hits;
    uint32_t set_int_707_hits;
    uint32_t set_int_910_hits;
    uint32_t flush_hits;
    uint32_t draw_hits;
    uint32_t last_set_int_pname;
    uint32_t last_surf_id;
    int32_t  open_kr;
    uint32_t first_unknown_get_int_pname;
    int32_t  get_int_fail_rc;
    /* Wave 64B: [7:0]=last_slot, [15:8]=prev_slot, [23:16]=last_err_slot (0xFF=none), [31:24]=last_err_rc_s8 */
    uint32_t last_call_trace;
} i9100_mali_v2_gl_probe_req_t;

typedef struct i9100_mali_v2_gl_probe_reply {
    uint32_t version;
    int32_t  status;
    uint32_t probe_calls;
    uint32_t reserved;
} i9100_mali_v2_gl_probe_reply_t;

I9100_MALI_V2_STATIC_ASSERT(gl_probe_req_size,
                            sizeof(i9100_mali_v2_gl_probe_req_t) == 64u);
I9100_MALI_V2_STATIC_ASSERT(gl_probe_rep_size,
                            sizeof(i9100_mali_v2_gl_probe_reply_t) == 16u);

/* =========================================================================
 * Selector 6: GEOM_DIAG (Wave 104A ES2 quad rejection-reason telemetry)
 * ========================================================================= */
#define I9100_MALI_GEOM_REJ_NO_GL_CTX          (1u << 0)
#define I9100_MALI_GEOM_REJ_BAD_MODE_OR_COUNT  (1u << 1)
#define I9100_MALI_GEOM_REJ_NO_VAO             (1u << 2)
#define I9100_MALI_GEOM_REJ_NO_POS_ATTRIB_EN   (1u << 3)
#define I9100_MALI_GEOM_REJ_NO_TEX_FOUND       (1u << 4)
#define I9100_MALI_GEOM_REJ_NO_PROG            (1u << 5)
#define I9100_MALI_GEOM_REJ_BAD_UNIFORM_CNT    (1u << 6)
#define I9100_MALI_GEOM_REJ_NO_MAT4_FOUND      (1u << 7)
#define I9100_MALI_GEOM_REJ_BAD_VIEWPORT       (1u << 8)
#define I9100_MALI_GEOM_REJ_NO_VBO_DATA        (1u << 9)
#define I9100_MALI_GEOM_REJ_NO_IBO_DATA        (1u << 10)
#define I9100_MALI_GEOM_REJ_DEGEN_OR_CLIP      (1u << 11)
#define I9100_MALI_GEOM_REJ_NO_UV_ATTRIB       (1u << 12)
#define I9100_MALI_GEOM_REJ_OTHER              (1u << 13)

/* Wave 107A: CPU-texel upload failure stage bitmask (cpu_upload_fail_mask) */
#define I9100_MALI_CPU_UPLOAD_FAIL_NULL_DESC   (1u << 0)
#define I9100_MALI_CPU_UPLOAD_FAIL_FLAGS_IOS   (1u << 1)
#define I9100_MALI_CPU_UPLOAD_FAIL_DIM_OR_PTR  (1u << 2)
#define I9100_MALI_CPU_UPLOAD_FAIL_BAD_FMT     (1u << 3)
#define I9100_MALI_CPU_UPLOAD_FAIL_BUDGET      (1u << 4)
#define I9100_MALI_CPU_UPLOAD_FAIL_BO_CREATE   (1u << 5)
#define I9100_MALI_CPU_UPLOAD_FAIL_BO_UPLOAD   (1u << 6)
#define I9100_MALI_CPU_UPLOAD_FAIL_NO_CONN     (1u << 7)

typedef struct i9100_mali_v2_geom_diag_req {
    uint32_t version;
    uint32_t es2_draw_calls;
    uint32_t va_draw_calls;
    uint32_t prim_draw_calls;
    uint32_t geom_ok_calls;
    uint32_t scissor_culled_calls;
    uint32_t geom_reject_mask;
    uint32_t first_reject_reason;
    uint32_t snap_is_indexed;
    uint32_t snap_mode;
    int32_t  snap_first;
    int32_t  snap_count;
    uint32_t snap_es2_enabled_mask;
    uint32_t snap_vp_w_bits;
    uint32_t snap_vp_h_bits;
    uint32_t snap_uniform_count;
    uint32_t snap_flags;
    uint32_t snap_mat4_slot;
    uint32_t snap_pos_pf;
    int32_t  snap_pos_stride;
    uint32_t snap_pos_pointer;
    uint32_t snap_vbo0_byte_size;
    uint32_t snap_index_type;
    uint32_t snap_indices_lo;
    uint32_t snap_ibo_byte_size;
    uint32_t snap_gl_ctx_lo;
    uint32_t snap_vao_lo;
    uint32_t snap_prog_lo;
    uint32_t snap_subcode;
    uint32_t snap_fb_wh;
    uint32_t snap_src_bo_and_quads;
    uint32_t snap_quad_diag;
    int16_t  ok_dst_rects[4][4]; /* Wave 104B: first 4 extracted dst_rects {x,y,w,h} */
    int16_t  ok_src_rects[4][4]; /* Wave 105A: first 4 extracted src_rects {x,y,w,h} */
    uint16_t ok_quad_meta[4][4]; /* Wave 105A: first 4 quad meta {src_w, src_h, blend_mode, src_kind} */
    /* Wave 107A: CPU-texel upload & 0-quad black-clear guard telemetry (tail-appended, +32B) */
    uint32_t cpu_upload_ok;
    uint32_t cpu_upload_fail_mask;
    int32_t  cpu_upload_last_err;
    uint32_t cpu_fail_w_h_flags_fmt[4];
    uint32_t black_clear_guarded;
} i9100_mali_v2_geom_diag_req_t;

typedef struct i9100_mali_v2_geom_diag_reply {
    uint32_t version;
    int32_t  status;
    uint32_t report_calls;
    uint32_t reserved;
} i9100_mali_v2_geom_diag_reply_t;

I9100_MALI_V2_STATIC_ASSERT(geom_diag_req_size,
                            sizeof(i9100_mali_v2_geom_diag_req_t) == 256u);
I9100_MALI_V2_STATIC_ASSERT(geom_diag_rep_size,
                            sizeof(i9100_mali_v2_geom_diag_reply_t) == 16u);

/* =========================================================================
 * Selector 7: BO_UPLOAD (Wave 106A CPU-texel upload into BO_OP_CREATE BO)
 * ========================================================================= */
typedef struct i9100_mali_v2_bo_upload_req {
    uint32_t version;
    uint32_t bo_handle;
    uint32_t dst_offset;
    uint32_t byte_len;
    uint64_t src_user_va;
    uint32_t width;
    uint32_t height;
    uint32_t src_stride;
    uint32_t dst_stride;
    uint64_t reserved0;
} i9100_mali_v2_bo_upload_req_t;

typedef struct i9100_mali_v2_bo_upload_reply {
    uint32_t version;
    int32_t  status;
    uint32_t bytes_copied;
    uint32_t reserved0;
} i9100_mali_v2_bo_upload_reply_t;

I9100_MALI_V2_STATIC_ASSERT(bo_upload_req_size,
                            sizeof(i9100_mali_v2_bo_upload_req_t) == 48u);
I9100_MALI_V2_STATIC_ASSERT(bo_upload_rep_size,
                            sizeof(i9100_mali_v2_bo_upload_reply_t) == 16u);

static inline int i9100_mali_v2_validate_bo_upload_req(
    const i9100_mali_v2_bo_upload_req_t *req)
{
    uint64_t row_bytes, src_total, dst_total;
    if (!req)
        return I9100_MALI_V2_ERR_NULL_PTR;
    if (req->version != I9100_MALI_ABI_V2_VERSION)
        return I9100_MALI_V2_ERR_BAD_VERSION;
    if (req->reserved0 != 0ULL)
        return I9100_MALI_V2_ERR_NONZERO_RESERVED;
    if (req->bo_handle == 0u)
        return I9100_MALI_V2_ERR_BAD_HANDLE;
    if (req->src_user_va == 0ULL)
        return I9100_MALI_V2_ERR_NULL_PTR;
    if (req->width < I9100_MALI_V2_MIN_DIM || req->width > I9100_MALI_V2_MAX_DIM ||
        req->height < I9100_MALI_V2_MIN_DIM || req->height > I9100_MALI_V2_MAX_DIM)
        return I9100_MALI_V2_ERR_BAD_DIM;
    row_bytes = (uint64_t)req->width * (uint64_t)I9100_MALI_V2_BGRA8888_BPP;
    if (req->src_stride < row_bytes || req->dst_stride < row_bytes ||
        (req->dst_stride & (I9100_MALI_V2_STRIDE_ALIGN_64 - 1u)) != 0u ||
        (req->dst_offset & 3u) != 0u)
        return I9100_MALI_V2_ERR_BAD_STRIDE;
    src_total = (uint64_t)req->height * (uint64_t)req->src_stride;
    dst_total = (uint64_t)req->height * (uint64_t)req->dst_stride;
    if (src_total == 0ULL || src_total > (uint64_t)I9100_MALI_V2_BO_MAX_BYTES ||
        dst_total == 0ULL || dst_total > (uint64_t)I9100_MALI_V2_BO_MAX_BYTES)
        return I9100_MALI_V2_ERR_TOO_LARGE;
    if ((uint64_t)req->byte_len != src_total)
        return I9100_MALI_V2_ERR_BAD_SIZE;
    if ((uint64_t)req->dst_offset + dst_total > (uint64_t)I9100_MALI_V2_BO_MAX_BYTES)
        return I9100_MALI_V2_ERR_TOO_LARGE;
    return I9100_MALI_V2_OK;
}

/* =========================================================================
 * Selector 8: DROP_DIAG (Wave 121A dropped/skipped draw & uniform telemetry)
 * ========================================================================= */
#define I9100_MALI_DROP_REASON_UNTEX_NOVC  1u
#define I9100_MALI_DROP_REASON_UNTEX_A0    2u
#define I9100_MALI_DROP_REASON_CPU_EMPTY   3u
#define I9100_MALI_DROP_REASON_SELF_FB     4u
#define I9100_MALI_DROP_REASON_IOSURF_OTH  5u
#define I9100_MALI_DROP_REASON_SAMP_NOBO   6u
#define I9100_MALI_DROP_REASON_DEGEN_CLIP  7u
#define I9100_MALI_DROP_REASON_OTHER       8u

typedef struct i9100_mali_drop_sample {
    uint8_t  reason;        /* 1..8 */
    uint8_t  flags;         /* bit0=sampler2d,1=uv,2=blend,3=scissor,4=rtt,5=iosurf,6=idx,7=vcol0 */
    uint8_t  u_count;       /* shader uniform count */
    uint8_t  vec4_count;    /* count of GL_FLOAT_VEC4 uniforms found */
    uint16_t es2_mask;      /* enabled vertex attrib bitmask */
    uint16_t tex0_fmt;      /* tex0 format or blend_mode */
    int16_t  dst_x;
    int16_t  dst_y;
    int16_t  dst_w;
    int16_t  dst_h;
    uint32_t vec4_0_rgba;   /* 1st GL_FLOAT_VEC4 uniform packed RGBA8888 (R<<24|G<<16|B<<8|A) */
    uint32_t tex0_wh_or_v1; /* if tex0 live: (tex0_w<<16)|tex0_h; else 2nd GL_FLOAT_VEC4 RGBA8888 */
} i9100_mali_drop_sample_t;

typedef struct i9100_mali_v2_drop_diag_req {
    uint32_t version;
    uint32_t drop_counts[8];
    uint32_t ok_solid_vcolor;
    uint32_t ok_alpha_mask_vcol;
    uint32_t ok_alpha_mask_novc;
    uint32_t ok_rgba_with_vcol;
    uint32_t sample_count;
    uint32_t reserved0;
    uint32_t reserved1;
    i9100_mali_drop_sample_t samples[8];
} i9100_mali_v2_drop_diag_req_t;

typedef struct i9100_mali_v2_drop_diag_reply {
    uint32_t version;
    int32_t  status;
    uint32_t report_calls;
    uint32_t reserved;
} i9100_mali_v2_drop_diag_reply_t;

I9100_MALI_V2_STATIC_ASSERT(drop_sample_size,
                            sizeof(i9100_mali_drop_sample_t) == 24u);
I9100_MALI_V2_STATIC_ASSERT(drop_diag_req_size,
                            sizeof(i9100_mali_v2_drop_diag_req_t) == 256u);
I9100_MALI_V2_STATIC_ASSERT(drop_diag_rep_size,
                            sizeof(i9100_mali_v2_drop_diag_reply_t) == 16u);

#ifdef __cplusplus
}
#endif

#endif /* I9100_MALI_USER_V2_H */
