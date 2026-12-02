//
// Created by BaoZhuang in 25/11/2026
//

#include "../concurrent/pool/ThreadPool.h" // must stay first
#include "GlacialLT.h"

#include <float.h>
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

// ═══════════════════════════════════════════════════════════════════
//  INTERNAL THREAD POOL MANAGEMENT (C23 Lock-Free Lazy Init)
// ═══════════════════════════════════════════════════════════════════

static Thrd* g_internal_pool = nullptr;
static _Atomic(int32_t) g_pool_state = 0; // 0 = uninit, 1 = initializing, 2 = ready

GLACIAL_API void glacial_lt_shutdown_pool(void) {
    Thrd* p = g_internal_pool;
    if (p != nullptr) {
        g_internal_pool = nullptr;
        ST(&g_pool_state, 0, memory_order_release);
        pool_destroy(p);
    }
}

static void atexit_shutdown_pool(void) {
    glacial_lt_shutdown_pool();
}

static Thrd* get_internal_pool(void) {
    int32_t state = LD(&g_pool_state, memory_order_acquire);
    if (state == 2) {
        return g_internal_pool;
    }

    int32_t expected = 0;
    if (CAS_S(
            &g_pool_state, &expected, 1, memory_order_acq_rel, memory_order_acquire)) {
        g_internal_pool = pool_create(0);
        if (g_internal_pool != nullptr) {
            atexit(atexit_shutdown_pool);
        }
        ST(&g_pool_state, 2, memory_order_release);
        return g_internal_pool;
    }

    while (LD(&g_pool_state, memory_order_acquire) != 2) {
        cpu_relax();
    }
    return g_internal_pool;
}

// ═══════════════════════════════════════════════════════════════════
//  HELPERS
// ═══════════════════════════════════════════════════════════════════

static inline bool in_bounds(int32_t z, int32_t x, int32_t size) {
    return z >= 0 && z < size && x >= 0 && x < size;
}

static inline float local_max_slope(const float* h, int32_t i, int32_t z, int32_t x, int32_t size) {
    float hi = h[i];
    float best = 0.0f;
    for (int32_t d = 0; d < 8; d++) {
        int32_t nz = z + GLACIAL_DZ[d];
        int32_t nx = x + GLACIAL_DX[d];
        if (!in_bounds(nz, nx, size)) continue;
        float s = (hi - h[nz * size + nx]) / GLACIAL_DD[d];
        if (s > best) best = s;
    }
    return best;
}

static inline uint32_t float_to_ordered_u32(float f) {
    uint32_t bits = 0;
    memcpy(&bits, &f, sizeof(uint32_t));
    if ((bits & 0x80000000u) != 0u) {
        return ~bits;
    }
    return bits ^ 0x80000000u;
}

static int cmp_u64_asc(const void* a, const void* b) {
    uint64_t va = *(const uint64_t*)a;
    uint64_t vb = *(const uint64_t*)b;
    return (va > vb) - (va < vb);
}

// ═══════════════════════════════════════════════════════════════════
//  PARALLEL CONTEXT & WORKERS (ThreadPool.h)
// ═══════════════════════════════════════════════════════════════════

typedef struct GlacialParallelCtx {
    const GlacialLT* cfg;
    int32_t size;
    int32_t lo;
    int32_t hi;
    float ela_min;
    float inv_ela_range;
    const float* h_in;
    float* h;
    float* out_h;
    const uint8_t* prot;
    int8_t* flow_dir;
    const float* area;
    const float* a_ice;
    float* ice_thick;
    float* tau_b;
    float* u_sliding;
    float* mask;
    float* erosion_track;
    float* od_buf;
} GlacialParallelCtx;

static void dispatch_parallel(size_t n, ParallelFunc func, GlacialParallelCtx* ctx) {
    if (n == 0 || func == nullptr) return;
    Thrd* pool = get_internal_pool();
    if (pool != nullptr && n >= 1024) {
        pool_pde_parallel(pool, n, func, ctx);
    } else {
        ParallelRange r = {
            .start_idx = 0,
            .end_idx = n,
            .thread_id = 0,
            .user_data = ctx,
            .pool = nullptr
        };
        func(&r);
    }
}

static void worker_compute_mask(ParallelRange* range) {
    GlacialParallelCtx* ctx = (GlacialParallelCtx*)range->user_data;
    const float* h = ctx->h_in;
    float* mask = ctx->mask;
    float ela_min = ctx->ela_min;
    float inv_range = ctx->inv_ela_range;

    for (size_t i = range->start_idx; i < range->end_idx; i++) {
        float t = (h[i] - ela_min) * inv_range;
        t = nu_clamp(t, 0.0f, 1.0f);
        mask[i] = interpHermite(t);
    }
}

static void worker_compute_flow_dir(ParallelRange* range) {
    GlacialParallelCtx* ctx = (GlacialParallelCtx*)range->user_data;
    const float* h = ctx->h_in;
    int8_t* dir = ctx->flow_dir;
    int32_t size = ctx->size;

    for (size_t idx = range->start_idx; idx < range->end_idx; idx++) {
        int32_t i = (int32_t)idx;
        int32_t z = i / size;
        int32_t x = i - z * size;
        float hi = h[i];
        float best_slope = 0.0f;
        int32_t best_dir = -1;
        for (int32_t d = 0; d < 8; d++) {
            int32_t nz = z + GLACIAL_DZ[d];
            int32_t nx = x + GLACIAL_DX[d];
            if (!in_bounds(nz, nx, size)) continue;
            float s = (hi - h[nz * size + nx]) / GLACIAL_DD[d];
            if (s > best_slope) {
                best_slope = s;
                best_dir = d;
            }
        }
        dir[i] = (int8_t)best_dir;
    }
}

static void worker_compute_ice_thickness(ParallelRange* range) {
    GlacialParallelCtx* ctx = (GlacialParallelCtx*)range->user_data;
    const GlacialLT* cfg = ctx->cfg;
    const float* area = ctx->area;
    const float* mask = ctx->mask;
    float* ice_thick = ctx->ice_thick;

    for (size_t i = range->start_idx; i < range->end_idx; i++) {
        float m = mask[i];
        if (m < 0.1f) {
            ice_thick[i] = 0.0f;
            continue;
        }
        // Interpolation.h Q16.16 bounded conversion + NoiseUtil.h clamp
        int32_t q_area = ip_from_float(area[i]);
        float a_val = ip_to_float(q_area);
        float H = cfg->ICE_H_COEF * sqrtf(a_val > 0.0f ? a_val : area[i]);
        H = nu_min(H, cfg->MAX_ICE_THICK);
        ice_thick[i] = H * m;
    }
}

static void worker_compute_basal_stress(ParallelRange* range) {
    GlacialParallelCtx* ctx = (GlacialParallelCtx*)range->user_data;
    const GlacialLT* cfg = ctx->cfg;
    const float* h = ctx->h_in;
    const float* ice_thick = ctx->ice_thick;
    float* tau_b = ctx->tau_b;
    int32_t size = ctx->size;
    float rho_g_norm = (cfg->RHO_ICE * cfg->GRAVITY) / 10000.0f;

    for (size_t idx = range->start_idx; idx < range->end_idx; idx++) {
        int32_t i = (int32_t)idx;
        float H = ice_thick[i];
        if (H < 1.0f) {
            tau_b[i] = 0.0f;
            continue;
        }
        int32_t z = i / size;
        int32_t x = i - z * size;
        float S = local_max_slope(h, i, z, x, size);
        tau_b[i] = rho_g_norm * H * S;
    }
}

static void worker_compute_sliding_velocity(ParallelRange* range) {
    GlacialParallelCtx* ctx = (GlacialParallelCtx*)range->user_data;
    const GlacialLT* cfg = ctx->cfg;
    const float* tau_b = ctx->tau_b;
    const float* mask = ctx->mask;
    float* u_sliding = ctx->u_sliding;

    for (size_t i = range->start_idx; i < range->end_idx; i++) {
        u_sliding[i] = cfg->SLIDING_CS * tau_b[i] * mask[i];
    }
}

static void worker_glacial_carve(ParallelRange* range) {
    GlacialParallelCtx* ctx = (GlacialParallelCtx*)range->user_data;
    const GlacialLT* cfg = ctx->cfg;
    int32_t size = ctx->size;
    int32_t lo = ctx->lo;
    int32_t hi = ctx->hi;

    for (size_t idx = range->start_idx; idx < range->end_idx; idx++) {
        int32_t i = (int32_t)idx;
        int32_t z = i / size;
        int32_t x = i - z * size;
        if (z < lo || z >= hi || x < lo || x >= hi) continue;
        if (ctx->prot[i] || ctx->mask[i] < 0.1f) continue;

        float S = local_max_slope(ctx->h, i, z, x, size);
        if (S <= 0.0f) continue;

        float e_slide = cfg->EROSION_KG * ctx->u_sliding[i];
        float A = nu_max(ctx->a_ice[i], 1.0f);
        float e_stream = cfg->STREAM_KG * powf(A, cfg->STREAM_M) * powf(S, cfg->STREAM_N);

        float E = (e_slide + e_stream) * ctx->mask[i];
        E = nu_clamp(E, 0.0f, cfg->MAX_INCISION);
        if (E <= 0.0f) continue;

        ctx->h[i] -= E;
        ctx->erosion_track[i] += E;
    }
}

static void worker_glacial_overdeepening(ParallelRange* range) {
    GlacialParallelCtx* ctx = (GlacialParallelCtx*)range->user_data;
    const GlacialLT* cfg = ctx->cfg;
    int32_t size = ctx->size;
    int32_t lo = ctx->lo;
    int32_t hi = ctx->hi;

    for (size_t idx = range->start_idx; idx < range->end_idx; idx++) {
        int32_t i = (int32_t)idx;
        ctx->od_buf[i] = 0.0f;
        int32_t z = i / size;
        int32_t x = i - z * size;
        if (z < lo || z >= hi || x < lo || x >= hi) continue;
        if (ctx->prot[i] || ctx->mask[i] < 0.1f) continue;

        float A = ctx->area[i];
        if (A < cfg->MIN_DRAINAGE) continue;

        float lap = ctx->h[i - 1] + ctx->h[i + 1] + ctx->h[i - size] + ctx->h[i + size] - 4.0f * ctx->h[i];
        if (lap <= 0.0f) continue;

        float E = cfg->OVERDEEP_KOD * sqrtf(A) * lap * ctx->mask[i];
        ctx->od_buf[i] = nu_min(E, cfg->MAX_OVERDEEPEN);
    }
}

static void worker_glacial_smooth(ParallelRange* range) {
    GlacialParallelCtx* ctx = (GlacialParallelCtx*)range->user_data;
    const GlacialLT* cfg = ctx->cfg;
    int32_t size = ctx->size;

    for (size_t idx = range->start_idx; idx < range->end_idx; idx++) {
        int32_t i = (int32_t)idx;
        int32_t z = i / size;
        int32_t x = i - z * size;
        if (z < 1 || z >= size - 1 || x < 1 || x >= size - 1) {
            ctx->out_h[i] = ctx->h[i];
            continue;
        }
        if (ctx->prot[i] || ctx->mask[i] < 0.1f) {
            ctx->out_h[i] = ctx->h[i];
            continue;
        }
        float lap = ctx->h[i - 1] + ctx->h[i + 1] + ctx->h[i - size] + ctx->h[i + size] - 4.0f * ctx->h[i];
        ctx->out_h[i] = lerp(ctx->h[i], ctx->h[i] + lap, cfg->VALLEY_DV * ctx->mask[i]);
    }
}

// ═══════════════════════════════════════════════════════════════════
//  SEQUENTIAL / TOPOLOGICAL STAGES
// ═══════════════════════════════════════════════════════════════════

static void depression_fill(float* h, float* z, int32_t size, float eps) {
    int32_t n = size * size;
    memcpy(z, h, (size_t)n * sizeof(float));
    for (int32_t zz = 1; zz < size - 1; zz++) {
        int32_t row = zz * size;
        for (int32_t xx = 1; xx < size - 1; xx++) {
            z[row + xx] = FLT_MAX;
        }
    }

    bool changed = true;
    int32_t safety = 0;
    while (changed && safety++ < 24) {
        changed = false;
        for (int32_t zz = 1; zz < size - 1; zz++) {
            int32_t row = zz * size, row_up = row - size, row_dn = row + size;
            for (int32_t xx = 1; xx < size - 1; xx++) {
                int32_t i = row + xx;
                float m = z[row_up + xx];
                if (z[row + xx - 1] < m) m = z[row + xx - 1];
                if (z[row + xx + 1] < m) m = z[row + xx + 1];
                if (z[row_dn + xx] < m) m = z[row_dn + xx];
                float target = m + eps;
                if (h[i] > target) target = h[i];
                if (z[i] > target) { z[i] = target; changed = true; }
            }
        }
        for (int32_t zz = size - 2; zz >= 1; zz--) {
            int32_t row = zz * size, row_up = row - size, row_dn = row + size;
            for (int32_t xx = size - 2; xx >= 1; xx--) {
                int32_t i = row + xx;
                float m = z[row_up + xx];
                if (z[row + xx - 1] < m) m = z[row + xx - 1];
                if (z[row + xx + 1] < m) m = z[row + xx + 1];
                if (z[row_dn + xx] < m) m = z[row_dn + xx];
                float target = m + eps;
                if (h[i] > target) target = h[i];
                if (z[i] > target) { z[i] = target; changed = true; }
            }
        }
    }
    memcpy(h, z, (size_t)n * sizeof(float));
}

static void compute_ice_discharge(
    float discharge_kq,
    const float* mask,
    const int8_t* flow_dir,
    const int32_t* order,
    int32_t size,
    float* a_ice
) {
    int32_t n = size * size;
    memset(a_ice, 0, (size_t)n * sizeof(float));
    for (int32_t k = 0; k < n; k++) {
        int32_t i = order[k];
        float local = mask[i] > 0.1f ? mask[i] : 0.001f;
        a_ice[i] += discharge_kq * local;
        int8_t d = flow_dir[i];
        if (d < 0) continue;
        int32_t z = i / size;
        int32_t x = i - z * size;
        int32_t nz = z + GLACIAL_DZ[d];
        int32_t nx = x + GLACIAL_DX[d];
        if (!in_bounds(nz, nx, size)) continue;
        a_ice[nz * size + nx] += a_ice[i];
    }
}

static void glacial_lateral(
    const GlacialLT* cfg,
    float* h,
    const float* mask,
    const float* erosion_track,
    const uint8_t* prot,
    int32_t size,
    int32_t lo,
    int32_t hi,
    float* lateral_buf
) {
    int32_t n = size * size;
    memset(lateral_buf, 0, (size_t)n * sizeof(float));

    for (int32_t z = lo; z < hi; z++) {
        int32_t row = z * size;
        for (int32_t x = lo; x < hi; x++) {
            int32_t i = row + x;
            if (prot[i] || mask[i] < 0.1f) continue;
            float E = erosion_track[i];
            if (E <= 0.0f) continue;
            float lateral = E * cfg->LATERAL_KLAT * 0.25f;
            for (int32_t d = 0; d < 4; d++) {
                int32_t nz = z + GLACIAL_DZ[d];
                int32_t nx = x + GLACIAL_DX[d];
                if (nz < 1 || nz >= size - 1 || nx < 1 || nx >= size - 1) continue;
                lateral_buf[nz * size + nx] += lateral;
            }
        }
    }

    for (int32_t i = 0; i < n; i++) {
        if (lateral_buf[i] > 0.0f && !prot[i] && mask[i] >= 0.1f) {
            h[i] -= lateral_buf[i];
        }
    }
}

// ═══════════════════════════════════════════════════════════════════
//  EXPORTED FFI FUNCTIONS (100% C23)
// ═══════════════════════════════════════════════════════════════════

GLACIAL_API void glacial_lt_init_defaults(GlacialLT* cfg, int32_t seed, int32_t map_size, float ela) {
    if (cfg == nullptr) return;
    *cfg = (GlacialLT){
        .RHO_ICE        = 917.0f,
        .GRAVITY        = 9.81f,
        .SLIDING_CS     = 1.0e-2f,
        .ICE_H_COEF     = 0.8f,
        .MAX_ICE_THICK  = 80.0f,
        .EROSION_KG     = 2.0f,
        .DISCHARGE_KQ   = 1.0f,
        .STREAM_KG      = 0.0005f,
        .STREAM_M       = 0.5f,
        .STREAM_N       = 1.0f,
        .TRANSPORT_KT   = 0.6f,
        .MIN_CAPACITY   = 0.01f,
        .DEPOSIT_KD     = 0.35f,
        .LATERAL_KLAT   = 0.30f,
        .VALLEY_DV      = 0.12f,
        .OVERDEEP_KOD   = 0.00015f,
        .MAX_OVERDEEPEN = 2.5f,
        .CARVE_ITERS    = 3,
        .SETTLE_ITERS   = 2,
        .MAX_INCISION   = 6.0f,
        .MIN_DRAINAGE   = 24.0f,
        .BORDER_MARGIN  = 1,
        .MASK_FALLOFF   = 15.0f,
        .EPS            = 1e-4f,
        .seed           = seed,
        .mapSize        = map_size,
        .ela            = ela
    };
}

GLACIAL_API void glacial_lt_compute_mask(const GlacialLT* cfg, const float* h, int32_t n, float* mask) {
    if (cfg == nullptr || h == nullptr || mask == nullptr || n <= 0) return;
    float ela_min = cfg->ela - cfg->MASK_FALLOFF;
    float ela_max = cfg->ela + cfg->MASK_FALLOFF;
    GlacialParallelCtx ctx = {
        .cfg           = cfg,
        .ela_min       = ela_min,
        .inv_ela_range = 1.0f / (ela_max - ela_min),
        .h_in          = h,
        .mask          = mask
    };
    dispatch_parallel((size_t)n, worker_compute_mask, &ctx);
}

GLACIAL_API void glacial_lt_compute_flow_dir(const float* h, int32_t size, int8_t* dir) {
    if (h == nullptr || dir == nullptr || size <= 0) return;
    GlacialParallelCtx ctx = {
        .size     = size,
        .h_in     = h,
        .flow_dir = dir
    };
    dispatch_parallel((size_t)size * (size_t)size, worker_compute_flow_dir, &ctx);
}

GLACIAL_API void glacial_lt_build_descending_order(const float* h, int32_t n, uint64_t* buf, int32_t* order) {
    if (h == nullptr || buf == nullptr || order == nullptr || n <= 0) return;
    for (int32_t i = 0; i < n; i++) {
        uint32_t ord = float_to_ordered_u32(h[i]);
        uint32_t inv_ord = ~ord;
        buf[i] = ((uint64_t)inv_ord << 32) | (uint32_t)i;
    }
    qsort(buf, (size_t)n, sizeof(uint64_t), cmp_u64_asc);
    for (int32_t i = 0; i < n; i++) {
        order[i] = (int32_t)(buf[i] & 0xFFFFFFFFu);
    }
}

GLACIAL_API void glacial_lt_compute_flow_accumulation(const int8_t* flow_dir, const int32_t* order, int32_t size, float* out) {
    if (flow_dir == nullptr || order == nullptr || out == nullptr || size <= 0) return;
    int32_t n = size * size;
    for (int32_t i = 0; i < n; i++) out[i] = 1.0f;
    for (int32_t k = 0; k < n; k++) {
        int32_t i = order[k];
        int8_t d = flow_dir[i];
        if (d < 0) continue;
        int32_t z = i / size;
        int32_t x = i - z * size;
        int32_t nz = z + GLACIAL_DZ[d];
        int32_t nx = x + GLACIAL_DX[d];
        if (!in_bounds(nz, nx, size)) continue;
        out[nz * size + nx] += out[i];
    }
}

GLACIAL_API void glacial_lt_compute_ice_model(
    const GlacialLT* cfg,
    const float* h,
    const float* area,
    const float* mask,
    const int8_t* flow_dir,
    const int32_t* order,
    int32_t size,
    float* ice_thick,
    float* tau_b,
    float* u_sliding,
    float* a_ice
) {
    if (cfg == nullptr || h == nullptr || area == nullptr || mask == nullptr ||
        flow_dir == nullptr || order == nullptr || ice_thick == nullptr ||
        tau_b == nullptr || u_sliding == nullptr || a_ice == nullptr || size <= 0) {
        return;
    }

    size_t n = (size_t)size * (size_t)size;
    GlacialParallelCtx ctx = {
        .cfg       = cfg,
        .size      = size,
        .h_in      = h,
        .area      = area,
        .mask      = (float*)mask,
        .ice_thick = ice_thick,
        .tau_b     = tau_b,
        .u_sliding = u_sliding
    };

    dispatch_parallel(n, worker_compute_ice_thickness, &ctx);
    dispatch_parallel(n, worker_compute_basal_stress, &ctx);
    dispatch_parallel(n, worker_compute_sliding_velocity, &ctx);
    compute_ice_discharge(cfg->DISCHARGE_KQ, mask, flow_dir, order, size, a_ice);
}

GLACIAL_API void glacial_lt_carve(
    const GlacialLT* cfg,
    float* h,
    const float* a_ice,
    const float* u_sliding,
    const float* mask,
    float* erosion_track,
    const uint8_t* prot,
    int32_t size,
    int32_t border
) {
    if (cfg == nullptr || h == nullptr || a_ice == nullptr || u_sliding == nullptr ||
        mask == nullptr || erosion_track == nullptr || prot == nullptr || size <= 2) {
        return;
    }
    int32_t lo = (border + cfg->BORDER_MARGIN > 1) ? (border + cfg->BORDER_MARGIN) : 1;
    int32_t hi = size - lo;
    if (lo >= hi) return;

    GlacialParallelCtx ctx = {
        .cfg           = cfg,
        .size          = size,
        .lo            = lo,
        .hi            = hi,
        .h             = h,
        .prot          = prot,
        .a_ice         = a_ice,
        .u_sliding     = (float*)u_sliding,
        .mask          = (float*)mask,
        .erosion_track = erosion_track
    };
    dispatch_parallel((size_t)size * (size_t)size, worker_glacial_carve, &ctx);
}

GLACIAL_API void glacial_lt_transport(
    const GlacialLT* cfg,
    float* h,
    const float* a_ice,
    const float* u_sliding,
    const float* mask,
    const int8_t* flow_dir,
    const int32_t* order,
    const uint8_t* prot,
    int32_t size,
    int32_t border,
    float* flux,
    float* deposit_buf,
    float* erosion_buf,
    float* erosion_track
) {
    if (cfg == nullptr || h == nullptr || a_ice == nullptr || u_sliding == nullptr ||
        mask == nullptr || flow_dir == nullptr || order == nullptr || prot == nullptr ||
        flux == nullptr || deposit_buf == nullptr || erosion_buf == nullptr ||
        erosion_track == nullptr || size <= 2) {
        return;
    }

    int32_t n = size * size;
    memset(flux, 0, (size_t)n * sizeof(float));
    memset(deposit_buf, 0, (size_t)n * sizeof(float));
    memset(erosion_buf, 0, (size_t)n * sizeof(float));

    int32_t lo = (border + cfg->BORDER_MARGIN > 1) ? (border + cfg->BORDER_MARGIN) : 1;
    int32_t hi = size - lo;
    if (lo >= hi) return;

    for (int32_t k = 0; k < n; k++) {
        int32_t i = order[k];
        int32_t z = i / size;
        int32_t x = i - z * size;
        float qs_in = flux[i];
        bool outside = (z < lo || z >= hi || x < lo || x >= hi);

        if (outside || prot[i] || mask[i] < 0.1f) {
            int8_t d = flow_dir[i];
            if (d >= 0) {
                int32_t nz = z + GLACIAL_DZ[d];
                int32_t nx = x + GLACIAL_DX[d];
                if (in_bounds(nz, nx, size)) flux[nz * size + nx] += qs_in;
            }
            continue;
        }

        float S = local_max_slope(h, i, z, x, size);
        if (S <= 0.0f) {
            int8_t d = flow_dir[i];
            if (d >= 0) {
                int32_t nz = z + GLACIAL_DZ[d];
                int32_t nx = x + GLACIAL_DX[d];
                if (in_bounds(nz, nx, size)) flux[nz * size + nx] += qs_in;
            }
            continue;
        }

        float A = nu_max(a_ice[i], 1.0f);
        float e_slide = 0.5f * cfg->EROSION_KG * u_sliding[i];
        float e_stream = 0.5f * cfg->STREAM_KG * powf(A, cfg->STREAM_M) * powf(S, cfg->STREAM_N);
        float E = (e_slide + e_stream) * mask[i];
        E = nu_clamp(E, 0.0f, cfg->MAX_INCISION);
        erosion_buf[i] = E;
        erosion_track[i] += E;

        float qs_avail = qs_in + E;
        float qs_cap = cfg->TRANSPORT_KT * powf(A, cfg->STREAM_M) * S * mask[i];
        qs_cap = nu_max(qs_cap, cfg->MIN_CAPACITY);

        if (qs_avail > qs_cap) {
            float D = cfg->DEPOSIT_KD * (qs_avail - qs_cap);
            if (D < 0.0f) D = 0.0f;
            deposit_buf[i] = D;
            qs_avail -= D;
        }

        int8_t d = flow_dir[i];
        if (d >= 0) {
            int32_t nz = z + GLACIAL_DZ[d];
            int32_t nx = x + GLACIAL_DX[d];
            if (in_bounds(nz, nx, size)) flux[nz * size + nx] += qs_avail;
        }
    }

    for (int32_t i = 0; i < n; i++) {
        if (prot[i]) continue;
        h[i] += deposit_buf[i] - erosion_buf[i];
    }
}

GLACIAL_API void glacial_lt_valley_smooth(const GlacialLT* cfg, float* h, const float* mask, const uint8_t* prot, int32_t size) {
    if (cfg == nullptr || h == nullptr || mask == nullptr || prot == nullptr || size <= 2) return;
    size_t n = (size_t)size * (size_t)size;
    float* out = (float*)malloc(n * sizeof(float));
    if (out == nullptr) return;

    GlacialParallelCtx ctx = {
        .cfg   = cfg,
        .size  = size,
        .h     = h,
        .out_h = out,
        .prot  = prot,
        .mask  = (float*)mask
    };
    dispatch_parallel(n, worker_glacial_smooth, &ctx);
    memcpy(h, out, n * sizeof(float));
    free(out);
}

GLACIAL_API void glacial_lt_apply(
    const GlacialLT* cfg,
    float* heights,
    const uint8_t* erosion_mask,
    float* out_delta,
    int32_t size,
    int32_t border,
    int32_t iterations
) {
    if (cfg == nullptr || heights == nullptr || erosion_mask == nullptr || out_delta == nullptr || size <= 24) {
        return;
    }

    const int32_t n = size * size;
    const int32_t lo = (border + cfg->BORDER_MARGIN > 1) ? (border + cfg->BORDER_MARGIN) : 1;
    const int32_t hi = size - lo;
    if (lo >= hi) return;

    const size_t f_bytes = (size_t)n * sizeof(float);
    float* h_orig      = (float*)malloc(f_bytes);
    float* scratch_f   = (float*)malloc(f_bytes * 11);
    uint64_t* sort_buf = (uint64_t*)malloc((size_t)n * sizeof(uint64_t));
    int32_t* order     = (int32_t*)malloc((size_t)n * sizeof(int32_t));
    int8_t* flow_dir   = (int8_t*)malloc((size_t)n * sizeof(int8_t));

    if (h_orig == nullptr || scratch_f == nullptr || sort_buf == nullptr || order == nullptr || flow_dir == nullptr) {
        free(h_orig);
        free(scratch_f);
        free(sort_buf);
        free(order);
        free(flow_dir);
        return;
    }

    memcpy(h_orig, heights, f_bytes);
    memset(scratch_f, 0, f_bytes * 11);

    float* area          = scratch_f + 0 * n;
    float* a_ice         = scratch_f + 1 * n;
    float* ice_thick     = scratch_f + 2 * n;
    float* tau_b         = scratch_f + 3 * n;
    float* u_sliding     = scratch_f + 4 * n;
    float* mask          = scratch_f + 5 * n;
    float* erosion_track = scratch_f + 6 * n;
    float* flux          = scratch_f + 7 * n;
    float* deposit_buf   = scratch_f + 8 * n;
    float* erosion_buf   = scratch_f + 9 * n;
    float* temp_buf      = scratch_f + 10 * n;

    float ela_min = cfg->ela - cfg->MASK_FALLOFF;
    float ela_max = cfg->ela + cfg->MASK_FALLOFF;

    GlacialParallelCtx ctx = {
        .cfg           = cfg,
        .size          = size,
        .lo            = lo,
        .hi            = hi,
        .ela_min       = ela_min,
        .inv_ela_range = 1.0f / (ela_max - ela_min),
        .h_in          = heights,
        .h             = heights,
        .out_h         = temp_buf,
        .prot          = erosion_mask,
        .flow_dir      = flow_dir,
        .area          = area,
        .a_ice         = a_ice,
        .ice_thick     = ice_thick,
        .tau_b         = tau_b,
        .u_sliding     = u_sliding,
        .mask          = mask,
        .erosion_track = erosion_track,
        .od_buf        = temp_buf
    };

    int32_t iters = iterations > 1 ? iterations : 1;
    int32_t carve_iters  = (cfg->CARVE_ITERS  * iters) / 2; if (carve_iters  < 1) carve_iters  = 1;
    int32_t settle_iters = (cfg->SETTLE_ITERS * iters) / 2; if (settle_iters < 1) settle_iters = 1;

    // --- CARVE: ①②③④ ---
    for (int32_t it = 0; it < carve_iters; it++) {
        depression_fill(heights, temp_buf, size, cfg->EPS);
        dispatch_parallel((size_t)n, worker_compute_flow_dir, &ctx);
        glacial_lt_build_descending_order(heights, n, sort_buf, order);
        glacial_lt_compute_flow_accumulation(flow_dir, order, size, area);
        dispatch_parallel((size_t)n, worker_compute_mask, &ctx);
        dispatch_parallel((size_t)n, worker_compute_ice_thickness, &ctx);
        dispatch_parallel((size_t)n, worker_compute_basal_stress, &ctx);
        dispatch_parallel((size_t)n, worker_compute_sliding_velocity, &ctx);
        compute_ice_discharge(cfg->DISCHARGE_KQ, mask, flow_dir, order, size, a_ice);
        dispatch_parallel((size_t)n, worker_glacial_carve, &ctx);
    }

    // --- SETTLE: ②④⑤⑥⑦ ---
    for (int32_t it = 0; it < settle_iters; it++) {
        depression_fill(heights, temp_buf, size, cfg->EPS);
        dispatch_parallel((size_t)n, worker_compute_flow_dir, &ctx);
        glacial_lt_build_descending_order(heights, n, sort_buf, order);
        glacial_lt_compute_flow_accumulation(flow_dir, order, size, area);
        dispatch_parallel((size_t)n, worker_compute_mask, &ctx);
        dispatch_parallel((size_t)n, worker_compute_ice_thickness, &ctx);
        dispatch_parallel((size_t)n, worker_compute_basal_stress, &ctx);
        dispatch_parallel((size_t)n, worker_compute_sliding_velocity, &ctx);
        compute_ice_discharge(cfg->DISCHARGE_KQ, mask, flow_dir, order, size, a_ice);
        glacial_lt_transport(cfg, heights, a_ice, u_sliding, mask, flow_dir, order, erosion_mask,
                             size, border, flux, deposit_buf, erosion_buf, erosion_track);
    }

    // --- ⑧ LATERAL ---
    glacial_lateral(cfg, heights, mask, erosion_track, erosion_mask, size, lo, hi, temp_buf);

    // --- ⑩ OVERDEEPENING ---
    dispatch_parallel((size_t)n, worker_glacial_overdeepening, &ctx);
    for (int32_t i = 0; i < n; i++) {
        if (!erosion_mask[i]) heights[i] -= temp_buf[i];
    }

    // --- ⑨ SMOOTH ---
    dispatch_parallel((size_t)n, worker_glacial_smooth, &ctx);
    memcpy(heights, temp_buf, f_bytes);

    // --- COMPUTE DELTAS FOR JAVA WRITEBACK ---
    for (int32_t i = 0; i < n; i++) {
        out_delta[i] = heights[i] - h_orig[i];
    }

    free(h_orig);
    free(scratch_f);
    free(sort_buf);
    free(order);
    free(flow_dir);
}
