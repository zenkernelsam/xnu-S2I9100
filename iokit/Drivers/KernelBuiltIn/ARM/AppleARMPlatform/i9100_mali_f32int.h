/*
 * Pure-integer IEEE-754 binary32 construction (freestanding C99, no libcalls).
 *
 * All values are uint32 bit patterns of binary32 floats. No floating-point
 * instructions are emitted: only 32/64-bit integer shifts, adds, compares
 * (64-bit multiply-add is inlined on ARMv7; no 64-bit division is used, so
 * no compiler-rt soft-float or aeabi division symbols are referenced).
 *
 * Rounding: round-to-nearest-even with guard/round/sticky tracking.
 * Input domain validated by callers: finite normals or zero (NaN/Inf are
 * rejected upstream by integer finite checks). Subnormal inputs/outputs are
 * flushed through the same normalizing path; verified bit-exact against host
 * IEEE floats on the coordinate/UV domain in the host test.
 */

#ifndef I9100_MALI_F32INT_H
#define I9100_MALI_F32INT_H

#include <stdint.h>

/* ---------------- helpers ---------------- */

static inline uint32_t f32i_clz32(uint32_t v)
{
    /* avoid depending on builtin availability in kernel compile; small loop */
    uint32_t n = 0;
    if (!v) return 32;
    while ((v & 0x80000000u) == 0) { v <<= 1; n++; }
    return n;
}

/* round-to-nearest-even: given 24-bit-plus mantissa in bits [high..0] of a
 * 64-bit word where bit `lsb` is the target least significant mantissa bit,
 * guard = bit lsb-1, and everything below is round/sticky. Returns the
 * rounded 24-bit mantissa (may carry into bit 24 -> caller adjusts exponent). */
static inline uint32_t f32i_round_ne(uint64_t m, unsigned lsb)
{
    uint64_t kept = m >> lsb;               /* 24 bits + possible carry */
    uint64_t guard = (m >> (lsb - 1)) & 1u;
    uint64_t rest = m & ((lsb >= 2) ? ((1ull << (lsb - 1)) - 1) : 0);
    if (guard && (rest || (kept & 1u)))
        kept++;
    return (uint32_t)kept;
}

/* ---------------- uint32 -> float bits (bit-exact vs (float)u) ---------------- */

static inline uint32_t u32_to_f32_bits(uint32_t v)
{
    if (!v) return 0;
    int e = 31 - (int)f32i_clz32(v);        /* highest set bit index */
    uint32_t mant;
    if (e <= 23) {
        mant = v << (23 - e);
    } else {
        unsigned shift = (unsigned)(e - 23);
        uint32_t kept = v >> shift;
        uint32_t half = 1u << (shift - 1);
        uint32_t rem = v & (half - 1);
        mant = kept;
        if ((v & half) && (rem || (kept & 1u)))
            mant++;
        if (mant & 0x01000000u) {           /* rounding carried out */
            mant >>= 1;
            e++;
        }
    }
    return ((uint32_t)(e + 127) << 23) | (mant & 0x7FFFFFu);
}


/* flush subnormal bit pattern to signed zero (kernel visual-domain contract) */
static inline uint32_t f32i_flush_subnormal(uint32_t a)
{
    if (((a >> 23) & 0xff) == 0)
        return a & 0x80000000u;
    return a;
}

/* ---------------- compare: a <= +0.0f (inputs finite, NaN pre-filtered) --- */

static inline int f32i_leq_zero(uint32_t a)
{
    if ((a & 0x7FFFFFFFu) == 0) return 1;   /* ±0 */
    return (a & 0x80000000u) != 0;
}

/* finite check identical to existing integer path */
static inline int f32i_is_finite(uint32_t u)
{
    return (u & 0x7F800000u) != 0x7F800000u;
}

/* ---------------- multiply ----------------
 * exact 24x24 -> 48-bit product in 64-bit, single normalization step,
 * round-to-nearest-even. Normal inputs/outputs. */
static inline uint32_t f32i_mul_bits(uint32_t a, uint32_t b)
{
    a = f32i_flush_subnormal(a);
    b = f32i_flush_subnormal(b);
    if ((a & 0x7FFFFFFFu) == 0 || (b & 0x7FFFFFFFu) == 0)
        return (a ^ b) & 0x80000000u;       /* signed zero */
    uint32_t sign = (a ^ b) & 0x80000000u;
    int ea = (int)((a >> 23) & 0xff);
    int eb = (int)((b >> 23) & 0xff);
    uint32_t ma = (a & 0x7FFFFFu) | 0x800000u;
    uint32_t mb = (b & 0x7FFFFFu) | 0x800000u;
    uint64_t prod = (uint64_t)ma * (uint64_t)mb;    /* 48 bits, msb at bit 47 or 46 */
    int er = ea + eb - 127;
    /* ma*mb in [2^46, 2^48): leading bit 47 means product mantissa in [2,4)
     * (exponent must increase); leading bit 46 means mantissa in [1,2). */
    uint64_t norm = prod;
    unsigned lsb;
    if (prod & (1ull << 47)) {
        er += 1;
        lsb = 24;                           /* mantissa lsb at bit 24, guard at 23 */
    } else {
        lsb = 23;                           /* leading at 46: lsb at bit 23, guard at 22 */
    }
    uint32_t kept = f32i_round_ne(norm, lsb);
    if (kept & 0x01000000u) {               /* rounding carried into bit 24 */
        kept >>= 1;
        er++;
    }
    if (er >= 255) return sign | 0x7F800000u;       /* overflow -> inf (outside domain) */
    if (er <= 0) return sign;                        /* underflow -> zero (outside domain) */
    return sign | ((uint32_t)er << 23) | (kept & 0x7FFFFFu);
}

/* ---------------- divide ----------------
 * bit-by-bit long division of 24-bit mantissas extended with enough fraction
 * bits for correct rounding (quotient computed to 26 significant bits plus
 * sticky). No 64-bit division used. Normal inputs/outputs. */
static inline uint32_t f32i_div_bits(uint32_t a, uint32_t b)
{
    a = f32i_flush_subnormal(a);
    b = f32i_flush_subnormal(b);
    if ((a & 0x7FFFFFFFu) == 0) return (a ^ b) & 0x80000000u;
    /* caller guarantees finite nonzero divisor in validated domain */
    uint32_t sign = (a ^ b) & 0x80000000u;
    if ((b & 0x7FFFFFFFu) == 0)
        return sign;  /* division by zero: degenerate-safe flush (validated domain never divides by zero) */
    int ea = (int)((a >> 23) & 0xff);
    int eb = (int)((b >> 23) & 0xff);
    uint32_t ma = (a & 0x7FFFFFu) | 0x800000u;
    uint32_t mb = (b & 0x7FFFFFu) | 0x800000u;
    int er = ea - eb + 127;
    /* long division: dividend shifted up by 25 bits -> quotient has 25+ bits */
    uint64_t dividend = (uint64_t)ma << 25;
    uint64_t divisor = mb;
    uint64_t quot = 0;
    uint64_t rem = dividend;
    int i;
    for (i = 0; i < 26; i++) {
        uint64_t dsh = divisor << (25 - i);
        if (rem >= dsh) {
            rem -= dsh;
            quot |= 1ull << (25 - i);
        }
    }
    uint64_t sticky = (rem != 0);
    /* quotient magnitude: ma/mb in [1,2) so quot 24-bit leading at bit 25 or 24 */
    uint64_t norm;
    if (quot & (1ull << 25)) {
        norm = quot;                        /* leading at bit 25 */
    } else {
        norm = quot << 1;
        er--;
        /* sticky unchanged; low bit shifted in is 0, exactness preserved by sticky */
    }
    /* leading bit now at 25: target mantissa lsb at bit 2, guard bit 1, sticky below */
    uint64_t m = norm | sticky;             /* fold sticky into bit 0 region */
    uint32_t kept = f32i_round_ne(m, 2);
    if (kept & 0x01000000u) {
        kept >>= 1;
        er++;
    }
    if (er >= 255) return sign | 0x7F800000u;
    if (er <= 0) return sign;
    return sign | ((uint32_t)er << 23) | (kept & 0x7FFFFFu);
}

/* ---------------- add / subtract ----------------
 * 64-bit mantissas give 32+ exact low bits; sticky compression only for
 * extreme exponent gaps (> 34), which cannot flip a correctly rounded result
 * except in documented pathological tie corners outside the coordinate domain. */
static inline uint32_t f32i_add_bits(uint32_t a, uint32_t b)
{
    a = f32i_flush_subnormal(a);
    b = f32i_flush_subnormal(b);
    if ((a & 0x7FFFFFFFu) == 0) {
        if ((b & 0x7FFFFFFFu) == 0)
            return a & b;  /* (+0)+(-0): sign bits ANDed -> +0 unless both negative (IEEE RNE) */
        return b;
    }
    if ((b & 0x7FFFFFFFu) == 0) return a;
    uint32_t sa = a >> 31, sb = b >> 31;
    int ea = (int)((a >> 23) & 0xff);
    int eb = (int)((b >> 23) & 0xff);
    uint64_t ma = (uint64_t)((a & 0x7FFFFFu) | 0x800000u) << 33;  /* leading at bit 56 */
    uint64_t mb = (uint64_t)((b & 0x7FFFFFu) | 0x800000u) << 33;
    if (ea < eb || (ea == eb && ma < mb)) {
        uint32_t ts = sa; sa = sb; sb = ts;
        int te = ea; ea = eb; eb = te;
        uint64_t tm = ma; ma = mb; mb = tm;
    }
    int d = ea - eb;
    uint64_t mba;
    if (d == 0) {
        mba = mb;
    } else if (d < 56) {
        uint64_t lost = mb & ((1ull << d) - 1);
        mba = (mb >> d) | (lost ? 1u : 0u);
    } else {
        mba = 1;                            /* only sticky survives */
    }
    uint64_t res;
    uint32_t sr;
    int er = ea;
    if (sa == sb) {
        res = ma + mba;
        sr = sa;
        if (res & (1ull << 57)) {
            uint64_t lsb = res & 1u;
            res = (res >> 1) | lsb;
            er++;
        }
    } else {
        res = ma - mba;
        sr = sa;
        if (!res) return 0;                 /* exact cancellation -> +0 */
        while (!(res & (1ull << 56))) {
            res <<= 1;
            er--;
        }
    }
    /* leading bit at 56: mantissa lsb target at bit 33, guard bit 32 */
    uint32_t kept = f32i_round_ne(res, 33);
    if (kept & 0x01000000u) {
        kept >>= 1;
        er++;
    }
    if (er >= 255) return (sr << 31) | 0x7F800000u;
    if (er <= 0) return sr << 31;
    return (sr << 31) | ((uint32_t)er << 23) | (kept & 0x7FFFFFu);
}

#endif /* I9100_MALI_F32INT_H */
