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

/* =========================================================================
 * Wire Limits & Alignment Constraints
 * ========================================================================= */
#define I9100_MALI_V2_MIN_DIM              1u
#define I9100_MALI_V2_MAX_DIM              2048u
#define I9100_MALI_V2_BGRA8888_BPP         4u
#define I9100_MALI_V2_STRIDE_ALIGN_8       8u
#define I9100_MALI_V2_STRIDE_ALIGN_64      64u
#define I9100_MALI_V2_BO_MAX_BYTES         (16u * 1024u * 1024u) /* 16 MiB */
#define I9100_MALI_V2_MAX_QUADS            16u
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
    I9100_MALI_V2_ERR_HW_FAIL          = -21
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
 * Selector 1: BO_CREATE / BO_DESTROY
 * ========================================================================= */
#define I9100_MALI_BO_OP_CREATE            1u
#define I9100_MALI_BO_OP_DESTROY           2u

#define I9100_MALI_BO_TYPE_LINEAR_BGRA8888 1u
#define I9100_MALI_BO_TYPE_GENERIC_DATA    2u

#define I9100_MALI_BO_FLAG_CPU_MAPPABLE    (1u << 0)
#define I9100_MALI_BO_FLAG_STRIDE_64B      (1u << 1)
#define I9100_MALI_BO_FLAG_VALID_MASK      (I9100_MALI_BO_FLAG_CPU_MAPPABLE | \
                                            I9100_MALI_BO_FLAG_STRIDE_64B)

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
#define I9100_MALI_BLEND_MAX               I9100_MALI_BLEND_PREMUL_SRC_OVER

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
I9100_MALI_V2_STATIC_ASSERT(submit_req_size,   sizeof(i9100_mali_v2_submit_req_t)   == 808u);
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
        if (q->blend_mode > I9100_MALI_BLEND_MAX) {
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

#ifdef __cplusplus
}
#endif

#endif /* I9100_MALI_USER_V2_H */
