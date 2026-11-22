#pragma once

#include <stdint.h>
#include <stdbool.h>

#if defined(__clang__) || defined(__GNUC__)
#  define ALWAYS_INLINE static inline __attribute__((always_inline))
#elif defined(_MSC_VER)
#  define ALWAYS_INLINE static __forceinline
#else
#  define ALWAYS_INLINE static inline
#endif

/* ------------------------------------------------------------------ */
/* Constants. Fixed-point values are Q16.16 unless noted.             */
/* ------------------------------------------------------------------ */
constexpr uint32_t LUT_SIZE         = 256;
constexpr int32_t  FIX_SHIFT        = 16;
constexpr int32_t  FIX_ONE          = 1 << FIX_SHIFT;   /* 1.0      */
constexpr int32_t  FIX_HALF         = FIX_ONE >> 1;     /* 0.5      */
constexpr uint32_t FIX_MASK         = FIX_ONE - 1;
constexpr int32_t  FIX_LOG2_E       = 94548;            /* log2(e)  */
constexpr int32_t  FIX_LN2          = 45426;            /* ln(2)    */
constexpr int32_t  FIX_SQRT2        = 92682;            /* sqrt(2)  */
constexpr int32_t  LOGP1_THRESHOLD  = 1024;             /* 1/64     */
constexpr float    FIX_SCALE_F      = 65536.0f;
constexpr float    FIX_INV_SCALE_F  = 1.0f / 65536.0f;

/* ------------------------------------------------------------------ */
/* LUT layout.                                                         */
/* 16-bit tables store Q0.16 (value * 65536, clamped to 65535).        */
/* Anything that needs more range is stored as uint32 (tanpi_table).   */
/* ------------------------------------------------------------------ */
typedef struct LUT_s {
    uint16_t sin_quarter[LUT_SIZE + 1];    /* sin(pi/2 * i/256)           */
    uint16_t sinpi_quarter[129];           /* sin(pi * i/256), x in [0,.5]*/
    uint32_t tanpi_table[129];             /* tan(pi * i/256), Q16.16     */
    uint16_t atanpi_table[129];            /* atan(i/128) / pi            */
    uint16_t asinpi_table[129];            /* asin(i/128) / pi            */
    uint16_t log2_mantissa[LUT_SIZE + 1];  /* log2(1 + i/256)             */
    uint16_t exp2_fraction[LUT_SIZE + 1];  /* 2^(i/256) / 2               */
    uint16_t sqrt_mantissa[LUT_SIZE + 1];  /* sqrt(1 + i/256) - 1         */
    uint32_t reciprocal[LUT_SIZE + 1];     /* 2^31 / (1 + i/256)          */
} LUT_t;

extern const LUT_t LUT;   /* define once in a .c file, see generator below */

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

/* Linear interpolation, frac is an 8-bit fraction in [0, 255]. */
ALWAYS_INLINE int32_t ip_lerp8(int32_t y0, int32_t y1, uint32_t frac) {
    return y0 + (((y1 - y0) * (int32_t)frac) >> 8);
}

ALWAYS_INLINE float ip_to_float(int32_t q) {
    return (float)q * FIX_INV_SCALE_F;
}

ALWAYS_INLINE int32_t ip_from_float(float f) {
    float s = f * FIX_SCALE_F;
    if (s >=  2147483647.0f) return INT32_MAX;
    if (s <= -2147483648.0f) return INT32_MIN;
    return (int32_t)s;
}

/* num / den, both Q16.16, result Q16.16. */
ALWAYS_INLINE int32_t ip_div_fast(int32_t num, int32_t den) {
    if (den == 0) return INT32_MAX;

    uint32_t a = (den < 0) ? 0u - (uint32_t)den : (uint32_t)den;
    int s = __builtin_clz(a);                        /* a << s has top bit at 31 */
    uint32_t idx = ((a << s) >> 23) & 0xFF;          /* 8 bits below the leading 1 */

    int64_t inv = LUT.reciprocal[idx];               /* 2^31 / m, m in [1,2)      */
    int64_t r   = ((int64_t)num * inv) >> (46 - s);  /* 46 - s is always in [15,46] */
    if (den < 0) r = -r;

    if (r >  INT32_MAX) return INT32_MAX;
    if (r <  INT32_MIN) return INT32_MIN;
    return (int32_t)r;
}

/* ------------------------------------------------------------------ */
/* Trig, angle input in turns: 65536 = one full circle                 */
/* ------------------------------------------------------------------ */

ALWAYS_INLINE int32_t ip_sin(uint16_t turn) {
    uint32_t quad = turn >> 14;                      /* 0..3              */
    uint32_t q    = turn & 0x3FFF;                   /* offset in quadrant */
    uint32_t pos  = (quad & 1) ? (0x4000u - q) : q;  /* odd quadrants mirror */
    uint32_t idx  = pos >> 6;                        /* 0..256            */
    uint32_t frac = (pos & 0x3F) << 2;               /* 8-bit fraction    */

    int32_t y0 = LUT.sin_quarter[idx];
    int32_t y1 = LUT.sin_quarter[idx + (idx < LUT_SIZE)];
    int32_t va = ip_lerp8(y0, y1, frac);

    return (quad >= 2) ? -va : va;
}

ALWAYS_INLINE int32_t ip_cos(uint16_t turn) {
    return ip_sin((uint16_t)(turn + 0x4000u));       /* cos = sin shifted by 1/4 turn */
}

ALWAYS_INLINE int32_t ip_tan(uint16_t turn) {
    return ip_div_fast(ip_sin(turn), ip_cos(turn));
}

/* ------------------------------------------------------------------ */
/* Exponential and logarithm                                           */
/* ------------------------------------------------------------------ */

/* 2^x, x and result in Q16.16. */
ALWAYS_INLINE int32_t ip_exp2(int32_t x) {
    int32_t  I    = x >> FIX_SHIFT;                  /* floor(x)        */
    uint32_t F    = (uint32_t)x & FIX_MASK;          /* fraction of x   */
    uint32_t idx  = F >> 8;                          /* 0..255          */
    uint32_t frac = F & 0xFF;

    /* v = 2^F * 2^15, so the true result is v * 2^(I+1) in Q16.16 */
    int32_t v = ip_lerp8(LUT.exp2_fraction[idx], LUT.exp2_fraction[idx + 1], frac);

    int sh = I + 1;
    int64_t r;
    if (sh >= 0) {
        if (sh > 15) return INT32_MAX;               /* overflow guard */
        r = (int64_t)v << sh;
    } else {
        if (-sh > 31) return 0;                      /* underflow guard */
        r = (int64_t)v >> -sh;
    }
    return (int32_t)r;
}

/* e^x, x and result in Q16.16. */
ALWAYS_INLINE int32_t ip_exp(int32_t x) {
    int64_t x2 = ((int64_t)x * FIX_LOG2_E) >> FIX_SHIFT;   /* x * log2(e) */
    if (x2 >  INT32_MAX) x2 = INT32_MAX;
    if (x2 <  INT32_MIN) x2 = INT32_MIN;
    return ip_exp2((int32_t)x2);
}

/* log2(x) for x > 0. Input and output are Q16.16. */
ALWAYS_INLINE int32_t ip_log2(int32_t x) {
    if (x <= 0) return INT32_MIN;

    uint32_t u    = (uint32_t)x;
    int      msb  = 31 - __builtin_clz(u);
    int32_t  E    = msb - FIX_SHIFT;                          /* integer part */
    uint32_t norm = ((u << (31 - msb)) >> 15) & 0xFFFF;       /* mantissa fraction */
    uint32_t idx  = norm >> 8;
    uint32_t frac = norm & 0xFF;

    int32_t m = ip_lerp8(LUT.log2_mantissa[idx], LUT.log2_mantissa[idx + 1], frac);
    return E * FIX_ONE + m;
}

/* ln(1 + x), x in Q16.16 with x > -1. */
ALWAYS_INLINE int32_t ip_logp1(int32_t x) {
    if (x <= -FIX_ONE) return INT32_MIN;

    int32_t ax = (x < 0) ? -x : x;
    if (ax < LOGP1_THRESHOLD) {
        /* Series: x - x^2/2 + x^3/3 */
        int32_t x2 = (int32_t)(((int64_t)x * x) >> FIX_SHIFT);
        int32_t x3 = (int32_t)(((int64_t)x2 * x) >> FIX_SHIFT);
        return x - (x2 >> 1) + (int32_t)(((int64_t)x3 * 21845) >> FIX_SHIFT);
    }

    int32_t log2_val = ip_log2(FIX_ONE + x);
    return (int32_t)(((int64_t)log2_val * FIX_LN2) >> FIX_SHIFT);
}

/* base^exp, base >= 0, both Q16.16. */
ALWAYS_INLINE int32_t ip_powf(int32_t base, int32_t exp) {
    if (base < 0)  return 0;
    if (base == 0) return (exp == 0) ? FIX_ONE : 0;
    if (exp == 0)  return FIX_ONE;
    if (exp == FIX_ONE) return base;

    int64_t L_exp = ((int64_t)exp * ip_log2(base)) >> FIX_SHIFT;
    if (L_exp >  INT32_MAX) L_exp = INT32_MAX;
    if (L_exp <  INT32_MIN) L_exp = INT32_MIN;
    return ip_exp2((int32_t)L_exp);
}

/* sqrt(v), v and result in Q16.16. */
ALWAYS_INLINE int32_t ip_sqrt(uint32_t v) {
    if (v == 0) return 0;

    int msb = 31 - __builtin_clz(v);
    int es  = (msb - FIX_SHIFT) & ~1;                       /* even exponent */
    uint32_t norm = (es >= 0) ? (v >> es) : (v << -es);     /* in [2^16, 2^18) */

    bool halve = norm >= (2u << FIX_SHIFT);
    if (halve) norm >>= 1;                                  /* now in [2^16, 2^17) */

    uint32_t idx  = (norm - FIX_ONE) >> 8;
    uint32_t frac = (norm - FIX_ONE) & 0xFF;
    int32_t sq = FIX_ONE + ip_lerp8(LUT.sqrt_mantissa[idx],
                                    LUT.sqrt_mantissa[idx + 1], frac);
    if (halve) sq = (int32_t)(((int64_t)sq * FIX_SQRT2) >> FIX_SHIFT);

    int e = es / 2;
    return (e >= 0) ? (sq << e) : (sq >> -e);
}

/* ------------------------------------------------------------------ */
/* Rounding                                                            */
/* ------------------------------------------------------------------ */

ALWAYS_INLINE int32_t ip_floor(int32_t val) {
    return val >> FIX_SHIFT;
}

ALWAYS_INLINE int32_t ip_floor_xq16(int32_t val) {
    return val & ~(int32_t)FIX_MASK;
}

ALWAYS_INLINE int32_t ip_ceil(int32_t val) {
    return (val + (int32_t)FIX_MASK) >> FIX_SHIFT;
}

ALWAYS_INLINE int32_t ip_round(int32_t val) {
    return (val + FIX_HALF) >> FIX_SHIFT;
}

ALWAYS_INLINE int32_t ip_round_xq16(int32_t val) {
    return ((val + FIX_HALF) >> FIX_SHIFT) << FIX_SHIFT;
}

ALWAYS_INLINE int32_t ip_ceil_xq16(int32_t val) {
    return ((val + (int32_t)FIX_MASK) >> FIX_SHIFT) << FIX_SHIFT;
}

/* ------------------------------------------------------------------ */
/* "pi" functions: input and output are in units of pi                 */
/* ------------------------------------------------------------------ */

/* sin(pi * x), period 2. */
ALWAYS_INLINE int32_t ip_sinpi(int32_t x) {
    uint32_t X   = (uint32_t)x & 0x1FFFF;            /* x mod 2 */
    uint32_t neg = X >> FIX_SHIFT;                   /* 1 when x in [1, 2) */
    uint32_t P   = X & FIX_MASK;                     /* fraction in [0, 1) */

    /* sin(pi*P) = sin(pi*(1-P)) for P > 0.5 */
    uint32_t pos  = (P > (uint32_t)FIX_HALF) ? ((uint32_t)FIX_ONE - P) : P;
    uint32_t idx  = pos >> 8;                        /* 0..128 */
    uint32_t frac = pos & 0xFF;

    int32_t y0 = LUT.sinpi_quarter[idx];
    int32_t y1 = LUT.sinpi_quarter[idx + (idx < 128)];
    int32_t v  = ip_lerp8(y0, y1, frac);

    return neg ? -v : v;
}

ALWAYS_INLINE int32_t ip_sinpi_int(int32_t x) {
    return (ip_sinpi(x) + FIX_HALF) >> FIX_SHIFT;
}

ALWAYS_INLINE int32_t ip_cospi(int32_t x) {
    return ip_sinpi(x + FIX_HALF);
}

ALWAYS_INLINE int32_t ip_cospi_int(int32_t x) {
    return (ip_cospi(x) + FIX_HALF) >> FIX_SHIFT;
}

/* tan(pi * x), period 1. */
ALWAYS_INLINE int32_t ip_tanpi(int32_t x) {
    uint32_t P    = (uint32_t)x & FIX_MASK;          /* x mod 1 */
    int32_t  sign = 1;

    if (P > (uint32_t)FIX_HALF) {                    /* tan(pi*P) = -tan(pi*(1-P)) */
        P = (uint32_t)FIX_ONE - P;
        sign = -1;
    }

    if (P >= 32000) return sign * INT32_MAX;         /* near the asymptote at 0.5 */

    uint32_t idx  = P >> 8;                          /* 0..124 */
    uint32_t frac = P & 0xFF;
    int32_t y0 = (int32_t)LUT.tanpi_table[idx];
    int32_t y1 = (int32_t)LUT.tanpi_table[idx + 1];
    return sign * ip_lerp8(y0, y1, frac);
}

ALWAYS_INLINE int32_t ip_tanpi_int(int32_t x) {
    int32_t t = ip_tanpi(x);
    if (t > INT32_MAX - FIX_HALF) return INT32_MAX;
    if (t < INT32_MIN + FIX_HALF) return INT32_MIN;
    return (t + FIX_HALF) >> FIX_SHIFT;
}

/* atan(x) / pi, output in (-0.5, 0.5). */
ALWAYS_INLINE int32_t ip_atanpi(int32_t x) {
    if (x == 0) return 0;

    uint32_t ax = (x < 0) ? 0u - (uint32_t)x : (uint32_t)x;
    if (ax > (uint32_t)INT32_MAX) ax = INT32_MAX;
    int32_t res;

    if (ax <= (uint32_t)FIX_ONE) {                   /* |x| <= 1: table over [0, 1] */
        uint32_t idx  = ax >> 9;                     /* 1/128 per segment */
        uint32_t frac = (ax & 0x1FF) >> 1;
        res = ip_lerp8(LUT.atanpi_table[idx], LUT.atanpi_table[idx + 1], frac);
    } else {                                         /* atan(x) = 1/2 - atan(1/x) */
        uint32_t u    = (uint32_t)ip_div_fast(FIX_ONE, (int32_t)ax);  /* in (0, 1) */
        uint32_t idx  = u >> 9;
        uint32_t frac = (u & 0x1FF) >> 1;
        int32_t a = ip_lerp8(LUT.atanpi_table[idx], LUT.atanpi_table[idx + 1], frac);
        res = FIX_HALF - a;
    }
    return (x < 0) ? -res : res;
}

/* asin(x) / pi, x in Q16.16, output in [-0.5, 0.5]. */
ALWAYS_INLINE int32_t ip_asinpi(int32_t x) {
    if (x >=  FIX_ONE) return  FIX_HALF;
    if (x <= -FIX_ONE) return -FIX_HALF;

    uint32_t ax   = (x < 0) ? 0u - (uint32_t)x : (uint32_t)x;
    uint32_t idx  = ax >> 9;                         /* 0..127 */
    uint32_t frac = (ax & 0x1FF) >> 1;

    int32_t res = ip_lerp8(LUT.asinpi_table[idx], LUT.asinpi_table[idx + 1], frac);
    return (x < 0) ? -res : res;
}

/* acos(x) / pi, output in [0, 1]. */
ALWAYS_INLINE int32_t ip_acospi(int32_t x) {
    return FIX_HALF - ip_asinpi(x);
}

/* atan2(y, x) / pi, output in (-1, 1]. */
ALWAYS_INLINE int32_t ip_atan2pi(int32_t y, int32_t x) {
    if (x == 0) {
        if (y > 0) return  FIX_HALF;
        if (y < 0) return -FIX_HALF;
        return 0;
    }

    int32_t ax = (x < 0) ? -x : x;
    int32_t ay = (y < 0) ? -y : y;

    if (ay <= ax) {
        int32_t a = ip_atanpi(ip_div_fast(y, x));    /* in (-0.25, 0.25) */
        if (x > 0) return a;
        return (y >= 0) ? a + FIX_ONE : a - FIX_ONE; /* add or subtract pi */
    } else {
        int32_t a = ip_atanpi(ip_div_fast(x, y));
        return (y > 0) ? FIX_HALF - a : -FIX_HALF - a;
    }
}

/* ------------------------------------------------------------------ */
/* Hyperbolic functions                                                */
/* ------------------------------------------------------------------ */

ALWAYS_INLINE int32_t ip_asinh(int32_t x) {
    if (x == 0) return 0;

    int32_t  ax   = (x < 0) ? -x : x;
    uint32_t xsq  = (uint32_t)(((int64_t)ax * ax) >> FIX_SHIFT);
    int32_t  sq   = ip_sqrt(xsq + (uint32_t)FIX_ONE);

    int64_t arg = (int64_t)ax + sq;
    if (arg > INT32_MAX) arg = INT32_MAX;

    int32_t res = (int32_t)(((int64_t)ip_log2((int32_t)arg) * FIX_LN2) >> FIX_SHIFT);
    return (x < 0) ? -res : res;
}

ALWAYS_INLINE int32_t ip_atanh(int32_t x) {
    if (x >=  FIX_ONE) return INT32_MAX;
    if (x <= -FIX_ONE) return INT32_MIN + 1;
    if (x == 0) return 0;

    int32_t ax    = (x < 0) ? -x : x;
    int32_t ratio = ip_div_fast(FIX_ONE + ax, FIX_ONE - ax);   /* (1+x)/(1-x) */

    /* atanh(x) = 0.5 * ln(ratio) = 0.5 * ln2 * log2(ratio) */
    int32_t res = (int32_t)(((int64_t)ip_log2(ratio) * (FIX_LN2 >> 1)) >> FIX_SHIFT);
    return (x < 0) ? -res : res;
}

/* ------------------------------------------------------------------ */
/* Float wrappers                                                      */
/* ------------------------------------------------------------------ */

ALWAYS_INLINE float ip_sinpif(int32_t x)  { return ip_to_float(ip_sinpi(x));  }
ALWAYS_INLINE float ip_cospif(int32_t x)  { return ip_to_float(ip_cospi(x));  }
ALWAYS_INLINE float ip_tanpif(int32_t x)  { return ip_to_float(ip_tanpi(x));  }
ALWAYS_INLINE float ip_asinpif(int32_t x) { return ip_to_float(ip_asinpi(x)); }
ALWAYS_INLINE float ip_atanpif(int32_t x) { return ip_to_float(ip_atanpi(x)); }
ALWAYS_INLINE float ip_asinhf(int32_t x)  { return ip_to_float(ip_asinh(x));  }
ALWAYS_INLINE float ip_atanhf(int32_t x)  { return ip_to_float(ip_atanh(x));  }