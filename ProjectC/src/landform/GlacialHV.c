//
// Created by BaoZhuang on 26/11/2026.
//

#include "../concurrent/pool/ThreadPool.h"
#include "GlacialHV.h"
#include "../lib/matrix/Matrix.h"
#include "../lib/matrix/MatrixFastMath.h"
#include "../lib/matrix/MatrixPlus.h"

static void* hv_aligned_alloc(size_t align, size_t size) {
    if (size == 0) size = align;
#if defined(_WIN32) || defined(_WIN64)
    return _aligned_malloc(size, align);
#else
    size_t padded = ((size + align - 1) / align) * align;
    return aligned_alloc(align, padded);
#endif
}

static void hv_aligned_free(void* ptr) {
    if (!ptr) return;
#if defined(_WIN32) || defined(_WIN64)
    _aligned_free(ptr);
#else
    free(ptr);
#endif
}

static INLINE float hv_edge_diff(float d_a, float d_b) {
    float sum = d_a + d_b;
    return (sum > 1e-12f) ? (2.0f * d_a * d_b / sum) : 0.0f;
}

static INLINE void hv_row_bounds(const GlacialSIAEquations* eq, const ParallelRange* range,
                                 int32_t* out_y0, int32_t* out_y1) {
    const int32_t h = eq->height;
    const size_t total = (size_t)eq->width * (size_t)h;
    const int32_t r0 = 1;
    const int32_t r1 = (h > 2) ? (h - 1) : 1;
    const int32_t span = r1 - r0;

    int32_t y0 = r0 + (int32_t)((range->start_idx * (size_t)span) / total);
    int32_t y1 = r0 + (int32_t)((range->end_idx   * (size_t)span) / total);
    if (y0 < r0) y0 = r0;
    if (y1 > r1) y1 = r1;
    *out_y0 = y0;
    *out_y1 = y1;
}

static float hv_clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static double hv_clampd(double v, double lo, double hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

// =========================================================================
// PHA 1: Tuyến tính hóa Picard + Euler ẩn bằng Red-Black SOR
// (I - dt * L^(k)) H^(k+1) = H^(k) + dt * L_z^(k) z
// =========================================================================
static void hv_phase1_sor_red_black(const GlacialSIAEquations* eq, float dx, float omega_sor,
                                    int32_t y0, int32_t y1, int32_t parity) {
    const int32_t w = eq->width;
    const float dt = eq->dt;
    const float inv_dx2 = 1.0f / (dx * dx);

    int32_t y_start = y0 + (((y0 & 1) != parity) ? 1 : 0);
    for (int32_t y = y_start; y < y1; y += 2) {
        int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            int32_t idx = row + x;

            float dc = eq->d_curr[idx];
            float wl = dt * hv_edge_diff(dc, eq->d_curr[idx - 1]) * inv_dx2;
            float wr = dt * hv_edge_diff(dc, eq->d_curr[idx + 1]) * inv_dx2;
            float wd = dt * hv_edge_diff(dc, eq->d_curr[idx - w]) * inv_dx2;
            float wu = dt * hv_edge_diff(dc, eq->d_curr[idx + w]) * inv_dx2;

            float zc = eq->z[idx];
            float lz_z_dt =
                wl * (eq->z[idx - 1] - zc) +
                wr * (eq->z[idx + 1] - zc) +
                wd * (eq->z[idx - w] - zc) +
                wu * (eq->z[idx + w] - zc);

            if (eq->lap_rhs_z) {
                eq->lap_rhs_z[idx] = lz_z_dt / (dt > 1e-12f ? dt : 1.0f);
            }

            float rhs = eq->h_curr[idx] + lz_z_dt;
            float diag = 1.0f + wl + wr + wd + wu;
            float nb_sum =
                wl * eq->h_next[idx - 1] +
                wr * eq->h_next[idx + 1] +
                wd * eq->h_next[idx - w] +
                wu * eq->h_next[idx + w];

            float h_gs = (rhs + nb_sum) / diag;
            float h_sor = (1.0f - omega_sor) * eq->h_next[idx] + omega_sor * h_gs;
            eq->h_next[idx] = nu_max(0.0f, h_sor);
        }
    }
}

// =========================================================================
// PHA 2: Cập nhật S^(k+1) = ||\nabla(z + H^(k+1))|| và D^(k+1) = \Gamma * H^(n+2) * S^(n-1)
// =========================================================================
static void hv_phase2_update_sia_coeffs(const GlacialSIAEquations* eq, float dx,
                                        float d_max, float s_max,
                                        int32_t y0, int32_t y1) {
    const int32_t w = eq->width;
    const float inv_2dx = 0.5f / dx;
    const float exp_h = eq->n_glen + 2.0f; // n=3 -> 5
    const float exp_s = eq->n_glen - 1.0f; // n=3 -> 2

    for (int32_t y = y0; y < y1; ++y) {
        int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            int32_t idx = row + x;

            float hn = nu_max(0.0f, eq->h_next[idx]);
            float m  = eq->mask_m ? nu_clamp(eq->mask_m[idx], 0.0f, 1.0f) : 1.0f;

            float s_l = eq->z[idx - 1] + eq->h_next[idx - 1];
            float s_r = eq->z[idx + 1] + eq->h_next[idx + 1];
            float s_d = eq->z[idx - w] + eq->h_next[idx - w];
            float s_u = eq->z[idx + w] + eq->h_next[idx + w];

            float dsb_dx = (s_r - s_l) * inv_2dx;
            float dsb_dy = (s_u - s_d) * inv_2dx;
            float s = nu_clamp(sqrtf(dsb_dx * dsb_dx + dsb_dy * dsb_dy), 0.0f, s_max);
            eq->slope_s[idx] = s;

            float d_val = 0.0f;
            if (hn > 0.0f && m > 0.0f) {
                d_val = eq->gamma * powf(hn, exp_h) * powf(s, exp_s) * m;
                d_val = nu_clamp(d_val, 0.0f, d_max);
            }
            eq->d_next[idx] = d_val;
        }
    }
}

// =========================================================================
// PHA 3: Trượt đáy Weertman U_S = C_s (\rho g H S)^m và xói mòn E = K_G U_S^l
// =========================================================================
static void hv_phase3_sliding_erosion(const GlacialSIAEquations* eq, int32_t y0, int32_t y1) {
    if (!eq->u_sliding && !eq->erosion_e) return;

    const int32_t w = eq->width;
    for (int32_t y = y0; y < y1; ++y) {
        int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            int32_t idx = row + x;

            float h = nu_max(0.0f, eq->h_curr[idx]);
            float s = nu_max(0.0f, eq->slope_s[idx]);
            float tau_b = eq->rho * eq->g * h * s;

            float u_s = (tau_b > 0.0f) ? (eq->c_s * powf(tau_b, eq->m_exp)) : 0.0f;
            if (eq->u_sliding) {
                eq->u_sliding[idx] = u_s;
            }

            if (eq->erosion_e) {
                eq->erosion_e[idx] = (u_s > 0.0f) ? (eq->k_g * powf(u_s, eq->l_exp)) : 0.0f;
            }
        }
    }
}

// =========================================================================
// PHA 4: Dòng trầm tích q & phương trình Exner (1 - \lambda) \partial_t z = -\nabla \cdot q + E
// =========================================================================
static void hv_phase4_flux_exner(const GlacialSIAEquations* eq, float dx, int32_t y0, int32_t y1) {
    if (!eq->flux_q || !eq->erosion_e) return;

    const int32_t w = eq->width;
    const float inv_dx = 1.0f / dx;
    const float inv_one_minus_lambda = 1.0f / nu_max(1.0f - eq->lambda, 1e-6f);

    // 4a. Tính độ lớn dòng trầm tích q = K_t * u_sliding * slope_s (hoặc kèm area_a nếu có)
    for (int32_t y = y0; y < y1; ++y) {
        int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            int32_t idx = row + x;
            float u_s = eq->u_sliding ? nu_max(0.0f, eq->u_sliding[idx]) : 0.0f;
            float s   = nu_max(0.0f, eq->slope_s[idx]);
            float a_w = eq->area_a ? nu_max(1.0f, eq->area_a[idx]) : 1.0f;
            eq->flux_q[idx] = eq->k_t * u_s * s * sqrtf(a_w);
        }
    }

    // 4b. Cập nhật cao độ đáy z theo Exner: (1 - \lambda) \partial_t z = -\nabla \cdot q + E
    for (int32_t y = y0; y < y1; ++y) {
        int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            int32_t idx = row + x;

            // Sai phân trung tâm cho \nabla \cdot q theo hướng dốc hạ lưu
            float dq_dx = (eq->flux_q[idx + 1] - eq->flux_q[idx - 1]) * (0.5f * inv_dx);
            float dq_dy = (eq->flux_q[idx + w] - eq->flux_q[idx - w]) * (0.5f * inv_dx);
            float div_q = dq_dx + dq_dy;

            float dz_dt = (-div_q + eq->erosion_e[idx]) * inv_one_minus_lambda;
            eq->z[idx] += eq->dt * dz_dt;
        }
    }
}

// =========================================================================
// WORKER PDE CHO THREADPOOL (gọi qua pool_pde_parallel từ ngoài pool)
// =========================================================================
static void hv_glacial_pde_worker(ParallelRange* range) {
    HvSiaPoolCtx* args = (HvSiaPoolCtx*)range->user_data;
    GlacialSIAEquations* eq = args->eq;

    int32_t y0 = 0, y1 = 0;
    hv_row_bounds(eq, range, &y0, &y1);

    // Khởi tạo h_next <- h_curr
    for (size_t i = range->start_idx; i < range->end_idx; ++i) {
        eq->h_next[i] = eq->h_curr[i];
    }
    pool_pde_barrier(range);

    // Tính ELA mask nếu có cấu hình
    if (args->ela_mask && args->ela_mask->opts.enabled && eq->mask_m) {
        if (range->start_idx == 0) {
            hv_ela_mask_compute(args->ela_mask, eq->z, eq->mask_m);
        }
        pool_pde_barrier(range);
    }

    int32_t p_iters = (eq->picard_iters < 1) ? 1 : eq->picard_iters;
    int32_t s_iters = (args->sor_iters < 1) ? 1 : args->sor_iters;

    // --- PHA 1 & PHA 2: Vòng lặp Picard ---
    for (int32_t k = 0; k < p_iters; ++k) {
        for (int32_t s = 0; s < s_iters; ++s) {
            if (y0 < y1) hv_phase1_sor_red_black(eq, args->dx, args->omega_sor, y0, y1, 0);
            pool_pde_barrier(range);
            if (y0 < y1) hv_phase1_sor_red_black(eq, args->dx, args->omega_sor, y0, y1, 1);
            pool_pde_barrier(range);
        }

        if (y0 < y1) {
            hv_phase2_update_sia_coeffs(eq, args->dx, args->d_max, args->s_max, y0, y1);
        }
        pool_pde_barrier(range);

        for (size_t i = range->start_idx; i < range->end_idx; ++i) {
            eq->d_curr[i] = eq->d_next[i];
        }
        pool_pde_barrier(range);
    }

    // Chốt độ dày băng bước mới vào h_curr
    for (size_t i = range->start_idx; i < range->end_idx; ++i) {
        eq->h_curr[i] = eq->h_next[i];
    }
    pool_pde_barrier(range);

    // --- PHA 3: Trượt đáy & xói mòn ---
    if (y0 < y1) {
        if (args->erosion_pwl && args->erosion_pwl->opts.enabled) {
            hv_sliding_erosion(eq, args->erosion_pwl, y0, y1);
        } else {
            hv_phase3_sliding_erosion(eq, y0, y1);
        }
    }
    pool_pde_barrier(range);

    // --- PHA 4: Dòng trầm tích & Exner ---
    if (y0 < y1) {
        hv_phase4_flux_exner(eq, args->dx, y0, y1);
    }
    pool_pde_barrier(range);

    // --- PHA 5: Lateral & Overdeepening (nếu bật) ---
    if (y0 < y1 && args->lateral_od && args->lateral_od->opts.enabled) {
        hv_lateral_od_step_range(args->lateral_od, eq->z, eq->erosion_e, eq->area_a, eq->mask_m, eq->z, y0, y1);
    }
}

static void hv_apply_fixed_physics_defaults(GlacialSIAEquations* eq) {
    if (!eq) return;
    if (eq->rho <= 0.0f)     eq->rho = HV_CONST_RHO;
    if (eq->g <= 0.0f)       eq->g = HV_CONST_G;
    if (eq->n_glen <= 0.0f)  eq->n_glen = HV_CONST_N_GLEN;
    if (eq->gamma <= 0.0f)   eq->gamma = HV_CONST_GAMMA;
    if (eq->m_exp <= 0.0f)   eq->m_exp = HV_CONST_M_EXP;
    if (eq->l_exp <= 0.0f)   eq->l_exp = HV_CONST_L_EXP;
    if (eq->lambda <= 0.0f)  eq->lambda = HV_CONST_LAMBDA;
}

void hv_run_glacial_step(Thrd* pool, HvSiaPoolCtx* args) {
    if (!pool || !args || !args->eq || !args->eq->z || !args->eq->h_curr) {
        return;
    }
    GlacialSIAEquations* eq = args->eq;
    hv_apply_fixed_physics_defaults(eq);

    size_t total = (size_t)eq->width * (size_t)eq->height;
    bool local_h_next = false;
    bool local_d_curr = false;
    bool local_d_next = false;
    bool local_slope_s = false;

    // Tự động cấp phát nếu caller không cung cấp scratch buffers
    if (!eq->h_next) {
        eq->h_next = (float*)hv_aligned_alloc(CL, total * sizeof(float));
        local_h_next = true;
    }
    if (!eq->d_curr) {
        eq->d_curr = (float*)hv_aligned_alloc(CL, total * sizeof(float));
        local_d_curr = true;
    }
    if (!eq->d_next) {
        eq->d_next = (float*)hv_aligned_alloc(CL, total * sizeof(float));
        local_d_next = true;
    }
    if (!eq->slope_s) {
        eq->slope_s = (float*)hv_aligned_alloc(CL, total * sizeof(float));
        local_slope_s = true;
    }

    pool_pde_parallel(pool, total, hv_glacial_pde_worker, args);

    if (local_h_next)  { hv_aligned_free(eq->h_next);  eq->h_next = NULL; }
    if (local_d_curr)  { hv_aligned_free(eq->d_curr);  eq->d_curr = NULL; }
    if (local_d_next)  { hv_aligned_free(eq->d_next);  eq->d_next = NULL; }
    if (local_slope_s) { hv_aligned_free(eq->slope_s); eq->slope_s = NULL; }
}

HvGlacialFFIContext* hv_ffi_create_context(Thrd* pool, void* java_in_buffer, void* java_out_buffer, size_t data_size, GlacialSIAEquations* eq, HvSiaPoolCtx* args) {
    if (!pool || !eq || !args) return NULL;

    HvGlacialFFIContext* ctx = (HvGlacialFFIContext*)calloc(1, sizeof(HvGlacialFFIContext));
    if (!ctx) return NULL;

    hv_apply_fixed_physics_defaults(eq);

    ctx->pool = pool;
    ctx->eq = eq;
    ctx->args = args;
    ctx->copy_bytes = data_size;
    ctx->status = 0;

    // C tự quản lý cấp phát các scratch buffers nếu Java không truyền sang
    size_t total = (size_t)eq->width * (size_t)eq->height;
    if (total > 0) {
        if (!eq->h_next) {
            eq->h_next = (float*)hv_aligned_alloc(CL, total * sizeof(float));
            ctx->c_allocated_h_next = (eq->h_next != NULL);
        }
        if (!eq->d_curr) {
            eq->d_curr = (float*)hv_aligned_alloc(CL, total * sizeof(float));
            ctx->c_allocated_d_curr = (eq->d_curr != NULL);
        }
        if (!eq->d_next) {
            eq->d_next = (float*)hv_aligned_alloc(CL, total * sizeof(float));
            ctx->c_allocated_d_next = (eq->d_next != NULL);
        }
        if (!eq->u_sliding) {
            eq->u_sliding = (float*)hv_aligned_alloc(CL, total * sizeof(float));
            ctx->c_allocated_u_sliding = (eq->u_sliding != NULL);
        }
        if (!eq->lap_rhs_z) {
            eq->lap_rhs_z = (float*)hv_aligned_alloc(CL, total * sizeof(float));
            ctx->c_allocated_lap_rhs_z = (eq->lap_rhs_z != NULL);
        }
        if (!eq->slope_s) {
            eq->slope_s = (float*)hv_aligned_alloc(CL, total * sizeof(float));
            ctx->c_allocated_slope_s = (eq->slope_s != NULL);
        }
        if (!eq->erosion_e) {
            eq->erosion_e = (float*)hv_aligned_alloc(CL, total * sizeof(float));
            ctx->c_allocated_erosion_e = (eq->erosion_e != NULL);
        }
        if (!eq->flux_q) {
            eq->flux_q = (float*)hv_aligned_alloc(CL, total * sizeof(float));
            ctx->c_allocated_flux_q = (eq->flux_q != NULL);
        }
    }

    if (java_in_buffer || java_out_buffer || data_size > 0) {
        ctx->ffi_ctx = ffi_create_context(java_in_buffer, java_out_buffer, data_size);
        if (!ctx->ffi_ctx) {
            hv_ffi_destroy_context(ctx);
            return NULL;
        }
    }
    return ctx;
}

// Giải phóng context FFI general và các scratch buffers do C quản lý
void hv_ffi_destroy_context(HvGlacialFFIContext* ctx) {
    if (!ctx) return;
    if (ctx->eq) {
        if (ctx->c_allocated_h_next && ctx->eq->h_next)       { hv_aligned_free(ctx->eq->h_next);       ctx->eq->h_next = NULL; }
        if (ctx->c_allocated_d_curr && ctx->eq->d_curr)       { hv_aligned_free(ctx->eq->d_curr);       ctx->eq->d_curr = NULL; }
        if (ctx->c_allocated_d_next && ctx->eq->d_next)       { hv_aligned_free(ctx->eq->d_next);       ctx->eq->d_next = NULL; }
        if (ctx->c_allocated_u_sliding && ctx->eq->u_sliding) { hv_aligned_free(ctx->eq->u_sliding);   ctx->eq->u_sliding = NULL; }
        if (ctx->c_allocated_lap_rhs_z && ctx->eq->lap_rhs_z) { hv_aligned_free(ctx->eq->lap_rhs_z);   ctx->eq->lap_rhs_z = NULL; }
        if (ctx->c_allocated_slope_s && ctx->eq->slope_s)     { hv_aligned_free(ctx->eq->slope_s);     ctx->eq->slope_s = NULL; }
        if (ctx->c_allocated_erosion_e && ctx->eq->erosion_e) { hv_aligned_free(ctx->eq->erosion_e);   ctx->eq->erosion_e = NULL; }
        if (ctx->c_allocated_flux_q && ctx->eq->flux_q)       { hv_aligned_free(ctx->eq->flux_q);       ctx->eq->flux_q = NULL; }
    }
    if (ctx->ffi_ctx) {
        ffi_bridge_free_context(ctx->ffi_ctx);
        ctx->ffi_ctx = NULL;
    }
    free(ctx);
}

// Hàm FFI general đồng bộ: thực thi theo op_code từ luồng gọi Panama (ngoài worker pool)
int32_t hv_ffi_exec(HvGlacialFFIContext* ctx, uint32_t op_code) {
    if (!ctx || !ctx->pool || !ctx->eq || !ctx->args) {
        return -1;
    }
    ctx->op_code = op_code;
    ctx->status = 0;

    switch (op_code) {
        case HV_FFI_OP_GLACIAL_STEP: {
            hv_run_glacial_step(ctx->pool, ctx->args);

            // Nếu có cấu hình java_out_buffer và copy_bytes > 0 thì đổ kết quả (vd: h_curr) ra output buffer
            if (ctx->ffi_ctx && ctx->ffi_ctx->java_out_buffer && ctx->copy_bytes > 0 && ctx->eq->h_curr) {
                size_t max_bytes = ctx->ffi_ctx->data_size;
                size_t n_copy = (ctx->copy_bytes < max_bytes) ? ctx->copy_bytes : max_bytes;
                memcpy(ctx->ffi_ctx->java_out_buffer, ctx->eq->h_curr, n_copy);
            }
            break;
        }

        case HV_FFI_OP_COPY_OUT: {
            if (!ctx->ffi_ctx || !ctx->ffi_ctx->java_out_buffer || !ctx->eq->h_curr) {
                ctx->status = -2;
                return ctx->status;
            }
            size_t max_bytes = ctx->ffi_ctx->data_size;
            size_t n_copy = (ctx->copy_bytes < max_bytes) ? ctx->copy_bytes : max_bytes;
            memcpy(ctx->ffi_ctx->java_out_buffer, ctx->eq->h_curr, n_copy);
            break;
        }

        default:
            ctx->status = -3;
            break;
    }

    return ctx->status;
}

// Task chạy trên PCORE trong DAG pipeline (không gọi pool_pde_parallel bên trong worker)
static void* hv_ffi_dag_pcore_worker(TaskHandle* self, void* arg) {
    (void)self;
    FFMContext* ffm = (FFMContext*)arg;
    if (!ffm) return NULL;
    // Ví dụ thao tác nhẹ trên pcore_aligned_ptr nếu cần trước/sau khi điều phối
    return ffm->pcore_aligned_ptr;
}

// Nộp vào DAG pipeline sẵn có của ThreadPool (ECORE prep -> PCORE comp)
bool hv_ffi_submit_dag(HvGlacialFFIContext* ctx, pc_counter_t* counter) {
    if (!ctx || !ctx->pool || !ctx->ffi_ctx) return false;
    return pool_submit_ffi_dag_pipeline(ctx->pool, ctx->ffi_ctx, hv_ffi_dag_pcore_worker, counter);
}

void hv_pwl_default_options(HvErosionPwlOptions* opts) {
    if (!opts) return;
    opts->u_min = 0.0f;
    opts->enabled = true;
    opts->use_matrix_mode = false; // Mặc định FALSE -> Simple ON, Matrix OFF
    opts->clamp_above_u_max = true;
    opts->zero_on_non_positive_u = true;
}

void hv_pwl_build_uniform(HvErosionPwlTable* tbl, float k_g, float l_exp, float u_max, float* m_lut_buf, float* b_lut_buf, int32_t num_segments, int32_t grid_w, int32_t grid_h, float* m_diag_buf, float* b_vec_buf, const HvErosionPwlOptions* opts) {
    if (!tbl) return;
    HvErosionPwlOptions resolved;
    hv_pwl_default_options(&resolved);
    if (opts) {
        resolved = *opts;
    }

    const int32_t p_cnt = (num_segments > 0) ? num_segments : 64;
    const float lo = resolved.u_min;
    const float hi = (u_max > lo + 1e-6f) ? u_max : (lo + 10.0f);
    const float step = (hi - lo) / (float)p_cnt;

    tbl->num_segments = p_cnt;
    tbl->u_min = lo;
    tbl->u_max = hi;
    tbl->inv_step = (step > 1e-12f) ? (1.0f / step) : 0.0f;
    tbl->opts = resolved;
    tbl->c_allocated_buffers = false;

    // Tự cấp phát bộ đệm LUT nếu caller không truyền
    if (!m_lut_buf) {
        tbl->m_lut = (float*)hv_aligned_alloc(CL, (size_t)p_cnt * sizeof(float));
        tbl->c_allocated_buffers = true;
    } else {
        tbl->m_lut = m_lut_buf;
    }

    if (!b_lut_buf) {
        tbl->b_lut = (float*)hv_aligned_alloc(CL, (size_t)p_cnt * sizeof(float));
        tbl->c_allocated_buffers = true;
    } else {
        tbl->b_lut = b_lut_buf;
    }

    // Nếu chọn matrix mode mà không truyền m_diag_buf hoặc b_vec_buf, C tự cấp phát
    if (resolved.use_matrix_mode && grid_w > 0 && grid_h > 0) {
        size_t mat_cells = (size_t)grid_w * (size_t)grid_h;
        if (!m_diag_buf) {
            m_diag_buf = (float*)hv_aligned_alloc(CL, mat_cells * sizeof(float));
            tbl->c_allocated_buffers = true;
        }
        if (!b_vec_buf) {
            b_vec_buf = (float*)hv_aligned_alloc(CL, mat_cells * sizeof(float));
            tbl->c_allocated_buffers = true;
        }
    }

    const bool has_mat_bufs = (m_diag_buf != NULL && b_vec_buf != NULL && grid_w > 0 && grid_h > 0);
    if (resolved.use_matrix_mode && !has_mat_bufs) {
        tbl->opts.use_matrix_mode = false;
    }

    if (tbl->opts.use_matrix_mode) {
        tbl->mat_m_diag = (FloatMatrix){ .data = m_diag_buf, .width = grid_w, .height = grid_h };
        tbl->mat_b_vec  = (FloatMatrix){ .data = b_vec_buf,  .width = grid_w, .height = grid_h };
    } else {
        tbl->mat_m_diag = (FloatMatrix){ .data = NULL, .width = 0, .height = 0 };
        tbl->mat_b_vec  = (FloatMatrix){ .data = NULL, .width = 0, .height = 0 };
    }

    // Khớp tại trung điểm đoạn u_bar = (u_p + u_{p+1}) / 2
    for (int32_t p = 0; p < p_cnt; ++p) {
        float u0 = lo + (float)p * step;
        float u_bar = u0 + 0.5f * step;

        float e_bar = k_g * powf(u_bar, l_exp);
        float m_p = k_g * l_exp * powf(u_bar, l_exp - 1.0f);
        float b_p = e_bar - m_p * u_bar;

        tbl->m_lut[p] = m_p;
        tbl->b_lut[p] = b_p;
    }
}

void hv_ffi_build_erosion_pwl(
    HvErosionPwlTable* tbl,
    float k_g,
    float l_exp,
    float u_min,
    float u_max,
    float* m_lut_buf,
    float* b_lut_buf,
    int32_t num_segments,
    int32_t grid_w,
    int32_t grid_h,
    float* m_diag_buf,
    float* b_vec_buf,
    bool enabled,
    bool use_matrix_mode,
    bool clamp_above_u_max,
    bool zero_on_non_positive_u
) {
    if (!tbl) return;
    HvErosionPwlOptions opts;
    opts.u_min = u_min;
    opts.enabled = enabled;
    opts.use_matrix_mode = use_matrix_mode;
    opts.clamp_above_u_max = clamp_above_u_max;
    opts.zero_on_non_positive_u = zero_on_non_positive_u;
    hv_pwl_build_uniform(tbl, k_g, l_exp, u_max, m_lut_buf, b_lut_buf, num_segments, grid_w, grid_h, m_diag_buf, b_vec_buf, &opts);
}

void hv_pwl_destroy(HvErosionPwlTable* tbl) {
    if (!tbl) return;
    if (tbl->c_allocated_buffers) {
        if (tbl->m_lut) hv_aligned_free(tbl->m_lut);
        if (tbl->b_lut) hv_aligned_free(tbl->b_lut);
        if (tbl->mat_m_diag.data) hv_aligned_free(tbl->mat_m_diag.data);
        if (tbl->mat_b_vec.data) hv_aligned_free(tbl->mat_b_vec.data);
        tbl->m_lut = NULL;
        tbl->b_lut = NULL;
        tbl->mat_m_diag.data = NULL;
        tbl->mat_b_vec.data = NULL;
        tbl->c_allocated_buffers = false;
    }
}

static INLINE void hv_pwl_lookup_coeffs(const HvErosionPwlTable* tbl, float u, float* out_m, float* out_b) {
    if (u <= 0.0f && tbl->opts.zero_on_non_positive_u) {
        *out_m = 0.0f;
        *out_b = 0.0f;
        return;
    }
    if (u < tbl->u_min) {
        *out_m = tbl->m_lut[0];
        *out_b = tbl->b_lut[0];
        return;
    }
    if (u >= tbl->u_max) {
        int32_t last = tbl->num_segments - 1;
        *out_m = tbl->m_lut[last];
        *out_b = tbl->b_lut[last];
        return;
    }
    int32_t idx = (int32_t)((u - tbl->u_min) * tbl->inv_step);
    if (idx < 0) idx = 0;
    if (idx >= tbl->num_segments) idx = tbl->num_segments - 1;
    *out_m = tbl->m_lut[idx];
    *out_b = tbl->b_lut[idx];
}

static INLINE void hv_mat_diag_fma_row(
    float* e_row,
    const float* m_row,
    const float* u_row,
    const float* b_row,
    int32_t x_start,
    int32_t x_end
) {
    int32_t x = x_start;
#if defined(__AVX2__) && defined(__FMA__)
    for (; x + 8 <= x_end; x += 8) {
        __m256 vm = _mm256_loadu_ps(&m_row[x]);
        __m256 vu = _mm256_loadu_ps(&u_row[x]);
        __m256 vb = _mm256_loadu_ps(&b_row[x]);
        __m256 ve = _mm256_fmadd_ps(vm, vu, vb);
        _mm256_storeu_ps(&e_row[x], ve);
    }
#endif
    for (; x < x_end; ++x) {
        e_row[x] = m_row[x] * u_row[x] + b_row[x];
    }
}

static void hv_sliding_erosion(const GlacialSIAEquations* eq, const HvErosionPwlTable* pwl, int32_t y0, int32_t y1) {
    if (!eq->u_sliding && !eq->erosion_e) return;

    const int32_t w = eq->width;
    const bool use_pwl = (pwl != NULL && pwl->opts.enabled && pwl->m_lut != NULL && pwl->b_lut != NULL);

    // Độc quyền: true -> Matrix (tắt Simple); false -> Simple (tắt Matrix)
    const bool matrix_on = (use_pwl && pwl->opts.use_matrix_mode &&
                            pwl->mat_m_diag.data != NULL && pwl->mat_b_vec.data != NULL);
    const bool simple_on = !matrix_on;

    for (int32_t y = y0; y < y1; ++y) {
        int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            int32_t idx = row + x;

            float h = nu_max(0.0f, eq->h_curr[idx]);
            float s = nu_max(0.0f, eq->slope_s[idx]);
            float tau_b = eq->rho * eq->g * h * s;

            float u_s = (tau_b > 0.0f) ? (eq->c_s * fm_pow(tau_b, eq->m_exp)) : 0.0f;
            if (eq->u_sliding) {
                eq->u_sliding[idx] = u_s;
            }

            // SIMPLE MODE (chỉ chạy khi use_matrix_mode == false)
            if (eq->erosion_e && simple_on) {
                if (u_s <= 0.0f) {
                    eq->erosion_e[idx] = 0.0f;
                } else if (use_pwl) {
                    if (u_s >= pwl->u_max && !pwl->opts.clamp_above_u_max) {
                        eq->erosion_e[idx] = eq->k_g * fm_pow(u_s, eq->l_exp);
                    } else {
                        float m_p = 0.0f, b_p = 0.0f;
                        hv_pwl_lookup_coeffs(pwl, u_s, &m_p, &b_p);
                        eq->erosion_e[idx] = m_p * u_s + b_p;
                    }
                } else {
                    eq->erosion_e[idx] = eq->k_g * fm_pow(u_s, eq->l_exp);
                }
            }
        }
    }

    // MATRIX MODE: E = M * U + b (chỉ chạy khi use_matrix_mode == true, Simple đã tắt)
    if (eq->erosion_e && eq->u_sliding && matrix_on) {
        for (int32_t y = y0; y < y1; ++y) {
            int32_t row = y * w;
            for (int32_t x = 1; x < w - 1; ++x) {
                int32_t idx = row + x;
                float m_p = 0.0f, b_p = 0.0f;
                hv_pwl_lookup_coeffs(pwl, eq->u_sliding[idx], &m_p, &b_p);
                pwl->mat_m_diag.data[idx] = m_p;
                pwl->mat_b_vec.data[idx]  = b_p;
            }
        }

        for (int32_t y = y0; y < y1; ++y) {
            int32_t row = y * w;
            hv_mat_diag_fma_row(
                &eq->erosion_e[row],
                &pwl->mat_m_diag.data[row],
                &eq->u_sliding[row],
                &pwl->mat_b_vec.data[row],
                1,
                w - 1
            );
        }
    }
}

void hv_exner_sor_default_options(HvExnerSorOptions* opts) {
    if (!opts) return;
    opts->enabled = true;
    opts->use_matrix_mode = false; // Mặc định FALSE -> Simple ON, Matrix OFF
    opts->sor_iters = 8;
    opts->omega_sor = 1.2f;
    opts->flow_yaw_rad = 0.0f;
    opts->grad_eps = 1e-6f;
    opts->deg_eps = 1e-7f;
}

// Tính hệ số dòng c_ij^(k) từ đạo hàm q theo \nabla z, có xoay hướng dòng quanh Y (MatrixRotateY.h)
// và kiểm tra suy biến tensor 2x2 (MatrixTransform.h)
static inline void hv_exner_compute_edge_coeffs(float k_t, float area_a, float dz_dx, float dz_dy, float flow_yaw_rad, float grad_eps, float deg_eps, float inv_dx2, float* out_cw, float* out_ce, float* out_cs, float* out_cn) {
    float k_amp = k_t * fm_sqrt(fmaxf(area_a, 0.0f));
    float grad_norm = fm_sqrt(dz_dx * dz_dx + dz_dy * dz_dy);

    float nx = 0.0f;
    float nz = 0.0f;
    if (grad_norm > grad_eps) {
        nx = dz_dx / grad_norm;
        nz = dz_dy / grad_norm;
    }

    // Xoay hướng dòng n^(k) trên mặt phẳng ngang bằng MatrixRotateY.h
    if (fm_abs(flow_yaw_rad) > 1e-7f) {
        Mat2x1 n_vec = mat2x1_set(nx, nz);
        Mat2x1 n_rot = mat2x1_2d_rotate_y(&n_vec, flow_yaw_rad);
        nx = n_rot.m[0];
        nz = n_rot.m[1];
    }

    // Dựng ma trận hệ số cục bộ 2x2 và kiểm tra suy biến bằng MatrixTransform.h
    Mat2x2 local_tensor = mat2x2_set(
        k_amp * fmaxf(0.0f, nx), k_amp * 0.5f * nx,
        k_amp * 0.5f * nz, k_amp * fmaxf(0.0f, nz)
    );
    float scale = mat2x2_is_degenerate(&local_tensor, deg_eps) ? 0.5f : 1.0f;

    float base = k_amp * scale * inv_dx2;
    *out_cw = base * fmaxf(0.0f, -nx);
    *out_ce = base * fmaxf(0.0f,  nx);
    *out_cs = base * fmaxf(0.0f, -nz);
    *out_cn = base * fmaxf(0.0f,  nz);
}

// =========================================================================
// NHÁNH SIMPLE (Mặc định khi use_matrix_mode == false): SOR trực tiếp, tắt Matrix
// =========================================================================
static void hv_exner_sor_simple_step(const HvExnerSorSystem* sys, const float* z_k, const float* erosion_e, const float* area_a, float* z_out) {
    const int32_t w = sys->width;
    const int32_t h = sys->height;
    const float one_minus_lam = fmaxf(1.0f - sys->lambda, 1e-6f);
    const float dt = sys->dt;
    const float inv_2dx = 0.5f / sys->dx;
    const float inv_dx2 = 1.0f / (sys->dx * sys->dx);
    const float omega = sys->opts.omega_sor;
    const int32_t iters = (sys->opts.sor_iters > 0) ? sys->opts.sor_iters : 1;

    for (int32_t y = 1; y < h - 1; ++y) {
        int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            int32_t idx = row + x;
            z_out[idx] = z_k[idx];
        }
    }

    for (int32_t s = 0; s < iters; ++s) {
        for (int32_t y = 1; y < h - 1; ++y) {
            int32_t row = y * w;
            for (int32_t x = 1; x < w - 1; ++x) {
                int32_t idx = row + x;

                float zc = z_k[idx];
                float zl = z_k[idx - 1];
                float zr = z_k[idx + 1];
                float zd = z_k[idx - w];
                float zu = z_k[idx + w];

                float dz_dx = (zr - zl) * inv_2dx;
                float dz_dy = (zu - zd) * inv_2dx;
                float a_val = area_a ? area_a[idx] : 1.0f;

                float cw = 0.0f, ce = 0.0f, cs = 0.0f, cn = 0.0f;
                hv_exner_compute_edge_coeffs(
                    sys->k_t, a_val, dz_dx, dz_dy,
                    sys->opts.flow_yaw_rad, sys->opts.grad_eps, sys->opts.deg_eps, inv_dx2,
                    &cw, &ce, &cs, &cn
                );

                float c_sum = cw + ce + cs + cn;
                float e_val = erosion_e ? erosion_e[idx] : 0.0f;
                float rhs_i = one_minus_lam * zc + dt * e_val;

                float nb_flux =
                    cw * z_out[idx - 1] +
                    ce * z_out[idx + 1] +
                    cs * z_out[idx - w] +
                    cn * z_out[idx + w];

                float denom = one_minus_lam + dt * c_sum;
                float z_gs = (denom > 1e-12f) ? ((rhs_i + dt * nb_flux) / denom) : z_out[idx];
                z_out[idx] = (1.0f - omega) * z_out[idx] + omega * z_gs;
            }
        }
    }
}

// =========================================================================
// NHÁNH MATRIX (Khi use_matrix_mode == true): Lắp ráp FloatMatrix + SOR, tắt Simple
// [(1 - \lambda)I + \Delta t L_q^{(k)}] z^{(k+1)} = (1 - \lambda)z^{(k)} + \Delta t E^{(k)}
// =========================================================================
static void hv_exner_sor_matrix_step(HvExnerSorSystem* sys, const float* z_k, const float* erosion_e, const float* area_a, float* z_out) {
    const int32_t w = sys->width;
    const int32_t h = sys->height;
    const float one_minus_lam = fmaxf(1.0f - sys->lambda, 1e-6f);
    const float dt = sys->dt;
    const float inv_2dx = 0.5f / sys->dx;
    const float inv_dx2 = 1.0f / (sys->dx * sys->dx);
    const float omega = sys->opts.omega_sor;
    const int32_t iters = (sys->opts.sor_iters > 0) ? sys->opts.sor_iters : 1;

    for (int32_t y = 1; y < h - 1; ++y) {
        int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            int32_t idx = row + x;

            float zc = z_k[idx];
            float zl = z_k[idx - 1];
            float zr = z_k[idx + 1];
            float zd = z_k[idx - w];
            float zu = z_k[idx + w];

            float dz_dx = (zr - zl) * inv_2dx;
            float dz_dy = (zu - zd) * inv_2dx;
            float a_val = area_a ? area_a[idx] : 1.0f;

            float cw = 0.0f, ce = 0.0f, cs = 0.0f, cn = 0.0f;
            hv_exner_compute_edge_coeffs(
                sys->k_t, a_val, dz_dx, dz_dy,
                sys->opts.flow_yaw_rad, sys->opts.grad_eps, sys->opts.deg_eps, inv_dx2,
                &cw, &ce, &cs, &cn
            );

            sys->mat_c_west.data[idx]  = cw;
            sys->mat_c_east.data[idx]  = ce;
            sys->mat_c_south.data[idx] = cs;
            sys->mat_c_north.data[idx] = cn;

            float e_val = erosion_e ? erosion_e[idx] : 0.0f;
            sys->mat_rhs.data[idx] = one_minus_lam * zc + dt * e_val;
            z_out[idx] = zc;
        }
    }

    for (int32_t s = 0; s < iters; ++s) {
        for (int32_t y = 1; y < h - 1; ++y) {
            int32_t row = y * w;
            for (int32_t x = 1; x < w - 1; ++x) {
                int32_t idx = row + x;

                float cw = sys->mat_c_west.data[idx];
                float ce = sys->mat_c_east.data[idx];
                float cs = sys->mat_c_south.data[idx];
                float cn = sys->mat_c_north.data[idx];
                float c_sum = cw + ce + cs + cn;

                float nb_flux =
                    cw * z_out[idx - 1] +
                    ce * z_out[idx + 1] +
                    cs * z_out[idx - w] +
                    cn * z_out[idx + w];

                float denom = one_minus_lam + dt * c_sum;
                float z_gs = (denom > 1e-12f) ? ((sys->mat_rhs.data[idx] + dt * nb_flux) / denom) : z_out[idx];
                z_out[idx] = (1.0f - omega) * z_out[idx] + omega * z_gs;
            }
        }
    }
}

void hv_exner_sor_solve(HvExnerSorSystem* sys, const float* z_k, const float* erosion_e, const float* area_a, float* z_out) {
    if (!sys || !sys->opts.enabled || !z_k || !z_out) return;

    const bool has_matrices =
        sys->mat_c_east.data  != NULL &&
        sys->mat_c_west.data  != NULL &&
        sys->mat_c_north.data != NULL &&
        sys->mat_c_south.data != NULL &&
        sys->mat_rhs.data     != NULL;

    // Độc quyền: true -> Matrix ON (Simple OFF); false (mặc định) -> Simple ON (Matrix OFF)
    if (sys->opts.use_matrix_mode && has_matrices) {
        hv_exner_sor_matrix_step(sys, z_k, erosion_e, area_a, z_out);
    } else {
        hv_exner_sor_simple_step(sys, z_k, erosion_e, area_a, z_out);
    }
}

void hv_ffi_init_exner_sor(
    HvExnerSorSystem* sys,
    int32_t width,
    int32_t height,
    float dx,
    float dt,
    float lambda,
    float k_t,
    float* c_east_buf,
    float* c_west_buf,
    float* c_north_buf,
    float* c_south_buf,
    float* rhs_buf,
    bool enabled,
    bool use_matrix_mode,
    int32_t sor_iters,
    float omega_sor,
    float flow_yaw_rad,
    float grad_eps,
    float deg_eps,
    const float* z_k,
    const float* erosion_e,
    const float* area_a,
    float* z_out
) {
    if (!sys) return;
    sys->width = width;
    sys->height = height;
    sys->dx = dx;
    sys->dt = dt;
    sys->lambda = lambda;
    sys->k_t = k_t;

    hv_exner_sor_default_options(&sys->opts);
    sys->opts.enabled = enabled;
    sys->opts.use_matrix_mode = use_matrix_mode;
    sys->opts.sor_iters = sor_iters;
    sys->opts.omega_sor = omega_sor;
    sys->opts.flow_yaw_rad = flow_yaw_rad;
    sys->opts.grad_eps = grad_eps;
    sys->opts.deg_eps = deg_eps;

    sys->c_allocated_buffers = false;
    if (use_matrix_mode && width > 0 && height > 0) {
        size_t mat_cells = (size_t)width * (size_t)height;
        if (!c_east_buf) {
            c_east_buf  = (float*)hv_aligned_alloc(CL, mat_cells * sizeof(float));
            c_west_buf  = (float*)hv_aligned_alloc(CL, mat_cells * sizeof(float));
            c_north_buf = (float*)hv_aligned_alloc(CL, mat_cells * sizeof(float));
            c_south_buf = (float*)hv_aligned_alloc(CL, mat_cells * sizeof(float));
            rhs_buf     = (float*)hv_aligned_alloc(CL, mat_cells * sizeof(float));
            sys->c_allocated_buffers = true;
        }
    }

    bool has_bufs = use_matrix_mode && width > 0 && height > 0
                    && c_east_buf && c_west_buf && c_north_buf && c_south_buf && rhs_buf;

    sys->mat_c_east  = (FloatMatrix){ has_bufs ? c_east_buf  : NULL, has_bufs ? width : 0, has_bufs ? height : 0 };
    sys->mat_c_west  = (FloatMatrix){ has_bufs ? c_west_buf  : NULL, has_bufs ? width : 0, has_bufs ? height : 0 };
    sys->mat_c_north = (FloatMatrix){ has_bufs ? c_north_buf : NULL, has_bufs ? width : 0, has_bufs ? height : 0 };
    sys->mat_c_south = (FloatMatrix){ has_bufs ? c_south_buf : NULL, has_bufs ? width : 0, has_bufs ? height : 0 };
    sys->mat_rhs     = (FloatMatrix){ has_bufs ? rhs_buf     : NULL, has_bufs ? width : 0, has_bufs ? height : 0 };
    sys->opts.use_matrix_mode = has_bufs;

    hv_exner_sor_solve(sys, z_k, erosion_e, area_a, z_out);
}

void hv_exner_sor_destroy(HvExnerSorSystem* sys) {
    if (!sys) return;
    if (sys->c_allocated_buffers) {
        if (sys->mat_c_east.data)  hv_aligned_free(sys->mat_c_east.data);
        if (sys->mat_c_west.data)  hv_aligned_free(sys->mat_c_west.data);
        if (sys->mat_c_north.data) hv_aligned_free(sys->mat_c_north.data);
        if (sys->mat_c_south.data) hv_aligned_free(sys->mat_c_south.data);
        if (sys->mat_rhs.data)     hv_aligned_free(sys->mat_rhs.data);
        sys->mat_c_east.data = NULL;
        sys->mat_c_west.data = NULL;
        sys->mat_c_north.data = NULL;
        sys->mat_c_south.data = NULL;
        sys->mat_rhs.data = NULL;
        sys->c_allocated_buffers = false;
    }
}

void hv_ela_mask_default_options(HvElaMaskOptions* opts) {
    if (!opts) return;
    opts->enabled = true;
    opts->use_matrix_mode = false; // Mặc định FALSE -> Simple ON, Matrix OFF
    opts->clamp_output_01 = true;
    opts->z_ela = 1200.0f;
    opts->delta = 150.0f;
    opts->min_delta = 1e-4f;
    opts->mask_scale = 1.0f;
    opts->phase_yaw_rad = 0.0f;
}

static inline float hv_smoothstep01(float x) {
    float t = fminf(fmaxf(x, 0.0f), 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static inline float hv_ela_eval_scalar(
    float z_val,
    float z_ela,
    float delta,
    float min_delta,
    float mask_scale,
    bool clamp_01
) {
    float safe_delta = fmaxf(fm_abs(delta), fmaxf(min_delta, 1e-6f));
    float two_delta = 2.0f * safe_delta;
    float u = (z_val - (z_ela - safe_delta)) / two_delta;
    float m = hv_smoothstep01(u) * mask_scale;
    if (clamp_01) {
        m = fminf(fmaxf(m, 0.0f), 1.0f);
    }
    return m;
}

// =========================================================================
// NHÁNH SIMPLE (Mặc định khi use_matrix_mode == false): Tắt Matrix
// =========================================================================
static void hv_ela_mask_simple_step(
    const HvElaMaskSystem* sys,
    const float* z_k,
    float* mask_out
) {
    const int32_t total = sys->width * sys->height;
    const float z_ela = sys->opts.z_ela;
    const float delta = sys->opts.delta;
    const float min_delta = sys->opts.min_delta;
    const float scale = sys->opts.mask_scale;
    const bool clamp_01 = sys->opts.clamp_output_01;

    for (int32_t i = 0; i < total; ++i) {
        mask_out[i] = hv_ela_eval_scalar(z_k[i], z_ela, delta, min_delta, scale, clamp_01);
    }
}

// =========================================================================
// NHÁNH MATRIX (Khi use_matrix_mode == true): Dùng FloatMatrix, tắt Simple
// =========================================================================
static void hv_ela_mask_matrix_step(
    HvElaMaskSystem* sys,
    const float* z_k,
    float* mask_out
) {
    const int32_t w = sys->width;
    const int32_t h = sys->height;
    const int32_t total = w * h;
    const float z_ela = sys->opts.z_ela;
    const float delta = sys->opts.delta;
    const float min_delta = sys->opts.min_delta;
    const float scale = sys->opts.mask_scale;
    const bool clamp_01 = sys->opts.clamp_output_01;

    // Tùy chọn biến đổi không gian/pha bằng MatrixRotateY.h & MatrixTransform.h
    Mat2x2 rot2 = mat2x2_2d_rotate_y(sys->opts.phase_yaw_rad);
    float gain_factor = 1.0f;
    if (!mat2x2_is_degenerate(&rot2, 1e-6f)) {
        float tx = 0.0f, ty = 0.0f;
        mat2x2_2d_transform(&rot2, scale, 0.0f, &tx, &ty);
        float norm_t = fm_sqrt(tx * tx + ty * ty);
        if (norm_t > 1e-6f) {
            gain_factor = mat1d_transform(scale, norm_t / fmaxf(fm_abs(scale), 1e-6f));
        }
    }

    for (int32_t i = 0; i < total; ++i) {
        float m_val = hv_ela_eval_scalar(z_k[i], z_ela, delta, min_delta, gain_factor, clamp_01);
        sys->mat_mask.data[i] = m_val;
        mask_out[i] = m_val;
    }
}

void hv_ela_mask_compute(
    HvElaMaskSystem* sys,
    const float* z_k,
    float* mask_out
) {
    if (!sys || !sys->opts.enabled || !z_k || !mask_out) return;
    if (sys->width <= 0 || sys->height <= 0) return;

    const int32_t total = sys->width * sys->height;
    const bool has_matrix =
        sys->mat_mask.data != NULL &&
        sys->mat_mask.width == sys->width &&
        sys->mat_mask.height == sys->height;

    // Loại trừ lẫn nhau: true -> Matrix ON (Simple OFF); false (mặc định) -> Simple ON (Matrix OFF)
    if (sys->opts.use_matrix_mode && has_matrix) {
        hv_ela_mask_matrix_step(sys, z_k, mask_out);
    } else {
        hv_ela_mask_simple_step(sys, z_k, mask_out);
    }

    // Đảm bảo không có giá trị rác nếu có ghi đè
    (void)total;
}

void hv_ffi_init_ela_mask(
    HvElaMaskSystem* sys,
    int32_t width,
    int32_t height,
    float* mat_mask_buf,
    bool enabled,
    bool use_matrix_mode,
    bool clamp_output_01,
    float z_ela,
    float delta,
    float min_delta,
    float mask_scale,
    float phase_yaw_rad,
    const float* z_k,
    float* mask_out
) {
    if (!sys) return;
    sys->width = width;
    sys->height = height;

    hv_ela_mask_default_options(&sys->opts);
    sys->opts.enabled = enabled;
    sys->opts.use_matrix_mode = use_matrix_mode;
    sys->opts.clamp_output_01 = clamp_output_01;
    sys->opts.z_ela = z_ela;
    sys->opts.delta = delta;
    sys->opts.min_delta = min_delta;
    sys->opts.mask_scale = mask_scale;
    sys->opts.phase_yaw_rad = phase_yaw_rad;

    sys->c_allocated_buffers = false;
    if (use_matrix_mode && width > 0 && height > 0 && !mat_mask_buf) {
        mat_mask_buf = (float*)hv_aligned_alloc(CL, (size_t)width * (size_t)height * sizeof(float));
        sys->c_allocated_buffers = true;
    }

    bool has_buf = use_matrix_mode && width > 0 && height > 0 && mat_mask_buf != NULL;
    sys->mat_mask = (FloatMatrix){ has_buf ? mat_mask_buf : NULL, has_buf ? width : 0, has_buf ? height : 0 };
    sys->opts.use_matrix_mode = has_buf;

    hv_ela_mask_compute(sys, z_k, mask_out);
}

void hv_ela_mask_destroy(HvElaMaskSystem* sys) {
    if (!sys) return;
    if (sys->c_allocated_buffers && sys->mat_mask.data) {
        hv_aligned_free(sys->mat_mask.data);
        sys->mat_mask.data = NULL;
        sys->c_allocated_buffers = false;
    }
}

void hv_lateral_od_default_options(HvLateralOdOptions* opts) {
    if (!opts) return;
    opts->enabled = true;
    opts->apply_ice_mask = true;
    opts->scale_by_dt = true;
    opts->k_lat = 0.15f;
    opts->k_od = 0.02f;
    opts->max_dz_per_step = 5.0f;
    opts->min_bed_z = -512.0f;
}

void hv_ffi_init_lateral_od(
    HvLateralOdSystem* sys,
    int32_t width,
    int32_t height,
    float dx,
    float dt,
    float* e_lat_out,
    float* e_od_out,
    float* laplacian_z_out,
    bool enabled,
    bool apply_ice_mask,
    bool scale_by_dt,
    float k_lat,
    float k_od,
    float max_dz_per_step,
    float min_bed_z
) {
    if (!sys) return;
    hv_lateral_od_default_options(&sys->opts);

    sys->width = width;
    sys->height = height;
    sys->dx = (dx > 1e-6f) ? dx : 1.0f;
    sys->dt = (dt > 0.0f) ? dt : 0.0f;

    sys->e_lat_out = e_lat_out;
    sys->e_od_out = e_od_out;
    sys->laplacian_z_out = laplacian_z_out;

    sys->opts.enabled = enabled;
    sys->opts.apply_ice_mask = apply_ice_mask;
    sys->opts.scale_by_dt = scale_by_dt;
    sys->opts.k_lat = fmaxf(0.0f, k_lat);
    sys->opts.k_od = fmaxf(0.0f, k_od);
    sys->opts.max_dz_per_step = (max_dz_per_step > 0.0f) ? max_dz_per_step : 5.0f;
    sys->opts.min_bed_z = min_bed_z;
    sys->c_allocated_buffers = false;
}

void hv_lateral_od_destroy(HvLateralOdSystem* sys) {
    if (!sys) return;
    if (sys->c_allocated_buffers) {
        if (sys->e_lat_out) hv_aligned_free(sys->e_lat_out);
        if (sys->e_od_out)  hv_aligned_free(sys->e_od_out);
        if (sys->laplacian_z_out) hv_aligned_free(sys->laplacian_z_out);
        sys->e_lat_out = NULL;
        sys->e_od_out = NULL;
        sys->laplacian_z_out = NULL;
        sys->c_allocated_buffers = false;
    }
}

void hv_lateral_od_step_range(
    const HvLateralOdSystem* sys,
    const float* z_in,
    const float* erosion_e,
    const float* area_a,
    const float* mask_m,
    float* z_out,
    int32_t y_start,
    int32_t y_end
) {
    if (!sys || !sys->opts.enabled || !z_in || !z_out) return;

    const int32_t w = sys->width;
    const int32_t h = sys->height;
    if (w < 3 || h < 3) return;

    const int32_t y0 = (y_start < 1) ? 1 : y_start;
    const int32_t y1 = (y_end > h - 1) ? (h - 1) : y_end;
    if (y0 >= y1) return;

    const float inv_dx2 = 1.0f / (sys->dx * sys->dx);
    const float time_factor = sys->opts.scale_by_dt ? sys->dt : 1.0f;
    const float k_lat = sys->opts.k_lat;
    const float k_od = sys->opts.k_od;
    const float max_dz = sys->opts.max_dz_per_step;
    const float min_z = sys->opts.min_bed_z;
    const bool use_mask = sys->opts.apply_ice_mask && (mask_m != NULL);

    float* const restrict e_lat_buf = sys->e_lat_out;
    float* const restrict e_od_buf  = sys->e_od_out;
    float* const restrict lap_buf   = sys->laplacian_z_out;

    for (int32_t y = y0; y < y1; ++y) {
        const int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            const int32_t idx = row + x;
            const int32_t idx_w = idx - 1;
            const int32_t idx_e = idx + 1;
            const int32_t idx_s = idx - w;
            const int32_t idx_n = idx + w;

            const float z_c = z_in[idx];

            // 1. Tính E_i^lat = k_lat * E_i tại tâm và thu nhận đóng góp 1/4 từ 4 hàng xóm
            // (Tương đương đối ngẫu của việc phân tán z_j -= E_i^lat / 4 sang 4 hàng xóm,
            // giúp chạy song song nhiều luồng trên dải hàng mà không bao giờ xung đột ghi nhớ)
            const float m_c = use_mask ? nu_clamp(mask_m[idx], 0.0f, 1.0f) : 1.0f;
            const float e_c = (erosion_e != NULL) ? fmaxf(0.0f, erosion_e[idx]) : 0.0f;
            const float e_lat_c = k_lat * e_c * m_c;

            float lat_from_neighbors = 0.0f;
            if (erosion_e != NULL && k_lat > 0.0f) {
                const float mw = use_mask ? nu_clamp(mask_m[idx_w], 0.0f, 1.0f) : 1.0f;
                const float me = use_mask ? nu_clamp(mask_m[idx_e], 0.0f, 1.0f) : 1.0f;
                const float ms = use_mask ? nu_clamp(mask_m[idx_s], 0.0f, 1.0f) : 1.0f;
                const float mn = use_mask ? nu_clamp(mask_m[idx_n], 0.0f, 1.0f) : 1.0f;

                const float ew = k_lat * fmaxf(0.0f, erosion_e[idx_w]) * mw;
                const float ee = k_lat * fmaxf(0.0f, erosion_e[idx_e]) * me;
                const float es = k_lat * fmaxf(0.0f, erosion_e[idx_s]) * ms;
                const float en = k_lat * fmaxf(0.0f, erosion_e[idx_n]) * mn;

                lat_from_neighbors = 0.25f * (ew + ee + es + en);
            }

            // 2. Overdeepening: E_i^od = k_od * A_i^0.5 * max(0, \nabla^2 z_i)
            const float lap_z = (z_in[idx_w] + z_in[idx_e] + z_in[idx_s] + z_in[idx_n] - 4.0f * z_c) * inv_dx2;
            const float pos_curv = fmaxf(0.0f, lap_z);
            const float area_val = (area_a != NULL) ? fmaxf(0.0f, area_a[idx]) : 0.0f;
            const float sqrt_area = sqrtf(area_val);
            const float e_od_c = k_od * sqrt_area * pos_curv * m_c;

            if (e_lat_buf != NULL) e_lat_buf[idx] = e_lat_c;
            if (e_od_buf  != NULL) e_od_buf[idx]  = e_od_c;
            if (lap_buf   != NULL) lap_buf[idx]   = lap_z;

            // 3. Cập nhật cao độ đáy z (chống sụt lún âm quá mức hoặc vượt ngưỡng max_dz)
            float dz_total = time_factor * (lat_from_neighbors + e_od_c);
            dz_total = nu_clamp(dz_total, 0.0f, max_dz);

            float z_new = z_c - dz_total;
            z_out[idx] = (z_new < min_z) ? min_z : z_new;
        }
    }

    // Sao chép giữ nguyên biên trên/dưới nếu thuộc phạm vi xử lý
    if (y_start <= 0) {
        for (int32_t x = 0; x < w; ++x) z_out[x] = z_in[x];
    }
    if (y_end >= h) {
        const int32_t last_row = (h - 1) * w;
        for (int32_t x = 0; x < w; ++x) z_out[last_row + x] = z_in[last_row + x];
    }
    for (int32_t y = y0; y < y1; ++y) {
        const int32_t row = y * w;
        z_out[row] = z_in[row];
        z_out[row + w - 1] = z_in[row + w - 1];
    }
}

void hv_lateral_od_solve(
    const HvLateralOdSystem* sys,
    const float* z_in,
    const float* erosion_e,
    const float* area_a,
    const float* mask_m,
    float* z_out
) {
    if (!sys) return;
    hv_lateral_od_step_range(sys, z_in, erosion_e, area_a, mask_m, z_out, 0, sys->height);
}

HvIceSolverKind hv_ice_flow_normalize_flags(HvIceSolverFlags* flags) {
    HvIceSolverFlags norm = {
        .use_sor = true,
        .use_cg = false,
        .use_bicgstab = false,
        ._pad0 = 0
    };

    if (!flags) {
        return ICE_SOLVER_SOR;
    }

    int selected_count = (flags->use_sor ? 1 : 0) +
                         (flags->use_cg ? 1 : 0) +
                         (flags->use_bicgstab ? 1 : 0);

    HvIceSolverKind chosen = ICE_SOLVER_SOR;
    if (selected_count == 1) {
        if (flags->use_cg) {
            chosen = ICE_SOLVER_CG;
        } else if (flags->use_bicgstab) {
            chosen = ICE_SOLVER_BICGSTAB;
        } else {
            chosen = ICE_SOLVER_SOR;
        }
    } else {
        // Không bật cờ nào (0) hoặc bật > 1 cờ cùng lúc: ép về mặc định SOR
        chosen = ICE_SOLVER_SOR;
    }

    norm.use_sor      = (chosen == ICE_SOLVER_SOR);
    norm.use_cg       = (chosen == ICE_SOLVER_CG);
    norm.use_bicgstab = (chosen == ICE_SOLVER_BICGSTAB);
    *flags = norm;
    return chosen;
}

HvIceSolverKind hv_ice_flow_set_solver(HvIceSolverFlags* flags, HvIceSolverKind kind) {
    if (!flags) return ICE_SOLVER_SOR;

    flags->use_sor      = (kind == ICE_SOLVER_SOR);
    flags->use_cg       = (kind == ICE_SOLVER_CG);
    flags->use_bicgstab = (kind == ICE_SOLVER_BICGSTAB);

    return hv_ice_flow_normalize_flags(flags);
}

void hv_ice_flow_default_params(HvIceFlowParams* params, int32_t width, int32_t height) {
    if (!params) return;
    memset(params, 0, sizeof(*params));
    params->width = width;
    params->height = height;
    params->picard_iters = 3;
    params->linear_iters = 32;
    params->dx = 1.0f;
    params->dy = 1.0f;
    params->dt = 0.05f;
    params->gamma = 1e-4f;
    params->omega_sor = 1.55f;
    params->tol = 1e-5f;
    params->a_dot_default = 0.02f;
    params->m_dot_default = 0.005f;
    params->min_h = 0.0f;
    params->max_h = 4096.0f;
    params->grad_s_cap = 10.0f;

    params->solver_flags.use_sor = true;
    params->solver_flags.use_cg = false;
    params->solver_flags.use_bicgstab = false;
    params->active_solver = ICE_SOLVER_SOR;
}

static bool hv_alloc_stencil5(HvStencil5* m, int32_t count) {
    size_t bytes = (size_t)count * sizeof(double);
    m->count = count;
    m->c = (double*)hv_aligned_alloc(CL, bytes);
    m->w = (double*)hv_aligned_alloc(CL, bytes);
    m->e = (double*)hv_aligned_alloc(CL, bytes);
    m->s = (double*)hv_aligned_alloc(CL, bytes);
    m->n = (double*)hv_aligned_alloc(CL, bytes);
    if (!m->c || !m->w || !m->e || !m->s || !m->n) return false;
    memset(m->c, 0, bytes);
    memset(m->w, 0, bytes);
    memset(m->e, 0, bytes);
    memset(m->s, 0, bytes);
    memset(m->n, 0, bytes);
    return true;
}

static void hv_free_stencil5(HvStencil5* m) {
    hv_aligned_free(m->c);
    hv_aligned_free(m->w);
    hv_aligned_free(m->e);
    hv_aligned_free(m->s);
    hv_aligned_free(m->n);
    m->c = m->w = m->e = m->s = m->n = NULL;
    m->count = 0;
}

static bool hv_alloc_krylov_if_needed(HvIceFlowCtx* ctx, HvIceSolverKind solver, size_t d_bytes) {
    if (solver != ICE_SOLVER_CG && solver != ICE_SOLVER_BICGSTAB) {
        return true; // SOR không cần mảng Krylov
    }
    ctx->r = (double*)hv_aligned_alloc(CL, d_bytes);
    ctx->u = (double*)hv_aligned_alloc(CL, d_bytes);
    ctx->v = (double*)hv_aligned_alloc(CL, d_bytes);
    ctx->q = (double*)hv_aligned_alloc(CL, d_bytes);
    if (!ctx->r || !ctx->u || !ctx->v || !ctx->q) return false;
    memset(ctx->r, 0, d_bytes);
    memset(ctx->u, 0, d_bytes);
    memset(ctx->v, 0, d_bytes);
    memset(ctx->q, 0, d_bytes);

    if (solver == ICE_SOLVER_BICGSTAB) {
        ctx->r0 = (double*)hv_aligned_alloc(CL, d_bytes);
        ctx->t  = (double*)hv_aligned_alloc(CL, d_bytes);
        if (!ctx->r0 || !ctx->t) return false;
        memset(ctx->r0, 0, d_bytes);
        memset(ctx->t, 0, d_bytes);
    }
    return true;
}

static void hv_free_ctx_buffers(HvIceFlowCtx* ctx) {
    if (!ctx) return;
    hv_free_stencil5(&ctx->A_mat);

    hv_aligned_free(ctx->h_curr_d);
    hv_aligned_free(ctx->h_work_d);
    hv_aligned_free(ctx->z_d);
    hv_aligned_free(ctx->d_k);
    hv_aligned_free(ctx->rhs);

    hv_aligned_free(ctx->r);
    hv_aligned_free(ctx->r0);
    hv_aligned_free(ctx->u);
    hv_aligned_free(ctx->v);
    hv_aligned_free(ctx->q);
    hv_aligned_free(ctx->t);

    hv_aligned_free(ctx->grid.h.data);
    hv_aligned_free(ctx->grid.z.data);
    hv_aligned_free(ctx->grid.s.data);
    hv_aligned_free(ctx->grid.accum.data);
    hv_aligned_free(ctx->grid.melt.data);
    hv_aligned_free(ctx->grid.grad_x.data);
    hv_aligned_free(ctx->grid.grad_y.data);
}

HvIceFlowCtx* hv_ffi_iceflow_create(
    Thrd* pool,
    int32_t width,
    int32_t height,
    int32_t picard_iters,
    int32_t linear_iters,
    float dx,
    float dy,
    float dt,
    float gamma,
    float omega_sor,
    float tol,
    float a_dot_default,
    float m_dot_default,
    float min_h,
    float max_h,
    float grad_s_cap,
    bool use_sor,
    bool use_cg,
    bool use_bicgstab,
    void* java_in_buf,
    void* java_out_buf,
    size_t ffi_byte_size
) {
    if (width < 3 || height < 3) return NULL;

    HvIceFlowCtx* ctx = (HvIceFlowCtx*)hv_aligned_alloc(CL, sizeof(HvIceFlowCtx));
    if (!ctx) return NULL;
    memset(ctx, 0, sizeof(HvIceFlowCtx));

    hv_ice_flow_default_params(&ctx->p, width, height);
    ctx->p.picard_iters = (picard_iters > 0) ? picard_iters : 1;
    ctx->p.linear_iters = (linear_iters > 0) ? linear_iters : 1;
    ctx->p.dx = (dx > 1e-6f) ? dx : 1.0f;
    ctx->p.dy = (dy > 1e-6f) ? dy : ctx->p.dx;
    ctx->p.dt = (dt > 0.0f) ? dt : 0.0f;
    ctx->p.gamma = fmaxf(0.0f, gamma);
    ctx->p.omega_sor = (omega_sor > 0.0f && omega_sor < 2.0f) ? omega_sor : 1.55f;
    ctx->p.tol = (tol > 0.0f) ? tol : 1e-5f;
    ctx->p.a_dot_default = a_dot_default;
    ctx->p.m_dot_default = m_dot_default;
    ctx->p.min_h = fmaxf(0.0f, min_h);
    ctx->p.max_h = (max_h > ctx->p.min_h) ? max_h : (ctx->p.min_h + 1024.0f);
    ctx->p.grad_s_cap = (grad_s_cap > 0.0f) ? grad_s_cap : 10.0f;

    ctx->p.solver_flags.use_sor = use_sor;
    ctx->p.solver_flags.use_cg = use_cg;
    ctx->p.solver_flags.use_bicgstab = use_bicgstab;
    ctx->p.active_solver = hv_ice_flow_normalize_flags(&ctx->p.solver_flags);

    ctx->pool = pool;
    INI(&ctx->job_counter, 0);
    INI(&ctx->last_status, 0);

    const int32_t count = width * height;
    const size_t d_bytes = (size_t)count * sizeof(double);
    const size_t f_bytes = (size_t)count * sizeof(float);

    ctx->grid.h      = (FloatMatrix){ .data = (float*)hv_aligned_alloc(CL, f_bytes), .width = width, .height = height };
    ctx->grid.z      = (FloatMatrix){ .data = (float*)hv_aligned_alloc(CL, f_bytes), .width = width, .height = height };
    ctx->grid.s      = (FloatMatrix){ .data = (float*)hv_aligned_alloc(CL, f_bytes), .width = width, .height = height };
    ctx->grid.accum  = (FloatMatrix){ .data = (float*)hv_aligned_alloc(CL, f_bytes), .width = width, .height = height };
    ctx->grid.melt   = (FloatMatrix){ .data = (float*)hv_aligned_alloc(CL, f_bytes), .width = width, .height = height };
    ctx->grid.grad_x = (FloatMatrix){ .data = (float*)hv_aligned_alloc(CL, f_bytes), .width = width, .height = height };
    ctx->grid.grad_y = (FloatMatrix){ .data = (float*)hv_aligned_alloc(CL, f_bytes), .width = width, .height = height };

    ctx->h_curr_d = (double*)hv_aligned_alloc(CL, d_bytes);
    ctx->h_work_d = (double*)hv_aligned_alloc(CL, d_bytes);
    ctx->z_d      = (double*)hv_aligned_alloc(CL, d_bytes);
    ctx->d_k      = (double*)hv_aligned_alloc(CL, d_bytes);
    ctx->rhs      = (double*)hv_aligned_alloc(CL, d_bytes);

    bool ok = ctx->grid.h.data && ctx->grid.z.data && ctx->grid.s.data &&
              ctx->grid.accum.data && ctx->grid.melt.data &&
              ctx->grid.grad_x.data && ctx->grid.grad_y.data &&
              ctx->h_curr_d && ctx->h_work_d && ctx->z_d && ctx->d_k && ctx->rhs &&
              hv_alloc_stencil5(&ctx->A_mat, count) &&
              hv_alloc_krylov_if_needed(ctx, ctx->p.active_solver, d_bytes);

    if (!ok) {
        hv_free_ctx_buffers(ctx);
        hv_aligned_free(ctx);
        return NULL;
    }

    mat_fill(&ctx->grid.h, 0.0f);
    mat_fill(&ctx->grid.z, 0.0f);
    mat_fill(&ctx->grid.s, 0.0f);
    mat_fill(&ctx->grid.accum, ctx->p.a_dot_default);
    mat_fill(&ctx->grid.melt, ctx->p.m_dot_default);
    mat_fill(&ctx->grid.grad_x, 0.0f);
    mat_fill(&ctx->grid.grad_y, 0.0f);

    if (java_in_buf || java_out_buf) {
        ctx->ffi_ctx = ffi_create_context(java_in_buf, java_out_buf, ffi_byte_size);
    }

    return ctx;
}

void hv_ffi_iceflow_set_solver_flags(
    HvIceFlowCtx* ctx,
    bool use_sor,
    bool use_cg,
    bool use_bicgstab
) {
    if (!ctx) return;
    ctx->p.solver_flags.use_sor = use_sor;
    ctx->p.solver_flags.use_cg = use_cg;
    ctx->p.solver_flags.use_bicgstab = use_bicgstab;
    ctx->p.active_solver = hv_ice_flow_normalize_flags(&ctx->p.solver_flags);
}

void hv_ffi_iceflow_load_grid(
    HvIceFlowCtx* ctx,
    const float* z_in,
    const float* h_in,
    const float* accum_in,
    const float* melt_in
) {
    if (!ctx) return;
    const size_t count = (size_t)ctx->p.width * (size_t)ctx->p.height;
    const size_t bytes = count * sizeof(float);

    if (z_in)     memcpy(ctx->grid.z.data, z_in, bytes);
    if (h_in)     memcpy(ctx->grid.h.data, h_in, bytes);
    if (accum_in) memcpy(ctx->grid.accum.data, accum_in, bytes);
    if (melt_in)  memcpy(ctx->grid.melt.data, melt_in, bytes);

    for (size_t i = 0; i < count; ++i) {
        ctx->z_d[i] = (double)ctx->grid.z.data[i];
        ctx->h_curr_d[i] = (double)ctx->grid.h.data[i];
        ctx->h_work_d[i] = ctx->h_curr_d[i];
    }
}

// Tính D^(k) = \Gamma * (H^(k))^5 * |\nabla S^(k)|^2 (Glen n = 3)
static void hv_compute_diffusivity_glen3(HvIceFlowCtx* ctx) {
    const int32_t w = ctx->p.width;
    const int32_t h = ctx->p.height;
    const size_t count = (size_t)w * (size_t)h;
    memset(ctx->d_k, 0, count * sizeof(double));

    const double gamma = (double)ctx->p.gamma;
    const double min_h = (double)ctx->p.min_h;
    const double cap = (double)ctx->p.grad_s_cap;
    const double inv_2dx = 0.5 / (double)ctx->p.dx;
    const double inv_2dy = 0.5 / (double)ctx->p.dy;

    for (int32_t y = 1; y < h - 1; ++y) {
        const int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            const int32_t idx = row + x;
            const double h_val = fmax(ctx->h_work_d[idx], min_h);
            if (h_val <= 0.0 || gamma <= 0.0) {
                ctx->d_k[idx] = 0.0;
                continue;
            }

            const double sw = ctx->z_d[idx - 1] + ctx->h_work_d[idx - 1];
            const double se = ctx->z_d[idx + 1] + ctx->h_work_d[idx + 1];
            const double ss = ctx->z_d[idx - w] + ctx->h_work_d[idx - w];
            const double sn = ctx->z_d[idx + w] + ctx->h_work_d[idx + w];

            const double ds_dx = hv_clampd((se - sw) * inv_2dx, -cap, cap);
            const double ds_dy = hv_clampd((sn - ss) * inv_2dy, -cap, cap);
            const double grad_s_sq = ds_dx * ds_dx + ds_dy * ds_dy;

            // Glen n = 3: H^(n+2) = H^5, |\nabla S|^(n-1) = |\nabla S|^2
            const double h2 = h_val * h_val;
            const double h5 = h2 * h2 * h_val;
            ctx->d_k[idx] = gamma * h5 * grad_s_sq;
        }
    }
}

// Dựng (I - \Delta t L(D^(k))) H^(k+1) = H^(k) + \Delta t L_z(D^(k)) z + \Delta t (\dot{a} - \dot{m})
static void hv_assemble_implicit_system(HvIceFlowCtx* ctx) {
    const int32_t w = ctx->p.width;
    const int32_t h = ctx->p.height;
    const size_t count = (size_t)w * (size_t)h;

    memset(ctx->A_mat.c, 0, count * sizeof(double));
    memset(ctx->A_mat.w, 0, count * sizeof(double));
    memset(ctx->A_mat.e, 0, count * sizeof(double));
    memset(ctx->A_mat.s, 0, count * sizeof(double));
    memset(ctx->A_mat.n, 0, count * sizeof(double));
    memset(ctx->rhs, 0, count * sizeof(double));

    const double dt = (double)ctx->p.dt;
    const double ax = dt / ((double)ctx->p.dx * (double)ctx->p.dx);
    const double ay = dt / ((double)ctx->p.dy * (double)ctx->p.dy);
    const float* accum_ptr = ctx->grid.accum.data;
    const float* melt_ptr  = ctx->grid.melt.data;

    for (int32_t y = 1; y < h - 1; ++y) {
        const int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            const int32_t idx = row + x;
            const double dc = ctx->d_k[idx];

            const double dw = 0.5 * (ctx->d_k[idx - 1] + dc);
            const double de = 0.5 * (dc + ctx->d_k[idx + 1]);
            const double ds = 0.5 * (ctx->d_k[idx - w] + dc);
            const double dn = 0.5 * (dc + ctx->d_k[idx + w]);

            const double zc = ctx->z_d[idx];
            const double lz_z =
                ax * (dw * (ctx->z_d[idx - 1] - zc) + de * (ctx->z_d[idx + 1] - zc)) +
                ay * (ds * (ctx->z_d[idx - w] - zc) + dn * (ctx->z_d[idx + w] - zc));

            const double a_dot = accum_ptr ? (double)accum_ptr[idx] : (double)ctx->p.a_dot_default;
            const double m_dot = melt_ptr  ? (double)melt_ptr[idx]  : (double)ctx->p.m_dot_default;

            ctx->A_mat.w[idx] = -ax * dw;
            ctx->A_mat.e[idx] = -ax * de;
            ctx->A_mat.s[idx] = -ay * ds;
            ctx->A_mat.n[idx] = -ay * dn;
            ctx->A_mat.c[idx] = 1.0 + ax * (dw + de) + ay * (ds + dn);
            ctx->rhs[idx]     = ctx->h_curr_d[idx] + dt * (a_dot - m_dot) + lz_z;
        }
    }
}

static void hv_apply_A(const HvIceFlowCtx* ctx, const double* x, double* out) {
    const int32_t w = ctx->p.width;
    const int32_t h = ctx->p.height;
    memset(out, 0, (size_t)w * (size_t)h * sizeof(double));

    for (int32_t y = 1; y < h - 1; ++y) {
        const int32_t row = y * w;
        for (int32_t x_i = 1; x_i < w - 1; ++x_i) {
            const int32_t idx = row + x_i;
            out[idx] =
                ctx->A_mat.c[idx] * x[idx] +
                ctx->A_mat.w[idx] * x[idx - 1] +
                ctx->A_mat.e[idx] * x[idx + 1] +
                ctx->A_mat.s[idx] * x[idx - w] +
                ctx->A_mat.n[idx] * x[idx + w];
        }
    }
}

static void hv_solve_linear_sor(HvIceFlowCtx* ctx) {
    const int32_t w = ctx->p.width;
    const int32_t h = ctx->p.height;
    const double omega = (double)ctx->p.omega_sor;
    const double lo = (double)ctx->p.min_h;
    const double hi = (double)ctx->p.max_h;

    for (int32_t it = 0; it < ctx->p.linear_iters; ++it) {
        for (int32_t y = 1; y < h - 1; ++y) {
            const int32_t row = y * w;
            for (int32_t x = 1; x < w - 1; ++x) {
                const int32_t idx = row + x;
                const double diag = ctx->A_mat.c[idx];
                if (diag <= 1e-15) continue;

                const double off_diag =
                    ctx->A_mat.w[idx] * ctx->h_work_d[idx - 1] +
                    ctx->A_mat.e[idx] * ctx->h_work_d[idx + 1] +
                    ctx->A_mat.s[idx] * ctx->h_work_d[idx - w] +
                    ctx->A_mat.n[idx] * ctx->h_work_d[idx + w];

                const double gs = (ctx->rhs[idx] - off_diag) / diag;
                const double next_h = (1.0 - omega) * ctx->h_work_d[idx] + omega * gs;
                ctx->h_work_d[idx] = hv_clampd(next_h, lo, hi);
            }
        }
    }
}

static double hv_dot_prod(const HvIceFlowCtx* ctx, const double* a, const double* b) {
    const int32_t w = ctx->p.width;
    const int32_t h = ctx->p.height;
    double sum = 0.0;
    for (int32_t y = 1; y < h - 1; ++y) {
        const int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            const int32_t idx = row + x;
            sum += a[idx] * b[idx];
        }
    }
    return sum;
}

static void hv_solve_linear_cg(HvIceFlowCtx* ctx) {
    const int32_t w = ctx->p.width;
    const int32_t h = ctx->p.height;
    const double lo = (double)ctx->p.min_h;
    const double hi = (double)ctx->p.max_h;
    const double tol_sq = (double)ctx->p.tol * (double)ctx->p.tol;

    hv_apply_A(ctx, ctx->h_work_d, ctx->q);
    double rs_old = 0.0;
    for (int32_t y = 1; y < h - 1; ++y) {
        const int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            const int32_t idx = row + x;
            const double ri = ctx->rhs[idx] - ctx->q[idx];
            ctx->r[idx] = ri;
            ctx->u[idx] = ri;
            rs_old += ri * ri;
        }
    }

    if (rs_old <= tol_sq) return;

    for (int32_t it = 0; it < ctx->p.linear_iters; ++it) {
        hv_apply_A(ctx, ctx->u, ctx->q);
        const double uAu = hv_dot_prod(ctx, ctx->u, ctx->q);
        if (fabs(uAu) <= 1e-30) break;

        const double alpha = rs_old / uAu;
        double rs_new = 0.0;
        for (int32_t y = 1; y < h - 1; ++y) {
            const int32_t row = y * w;
            for (int32_t x = 1; x < w - 1; ++x) {
                const int32_t idx = row + x;
                ctx->h_work_d[idx] = hv_clampd(ctx->h_work_d[idx] + alpha * ctx->u[idx], lo, hi);
                const double ri = ctx->r[idx] - alpha * ctx->q[idx];
                ctx->r[idx] = ri;
                rs_new += ri * ri;
            }
        }

        if (rs_new <= tol_sq) break;
        const double beta = rs_new / rs_old;
        for (int32_t y = 1; y < h - 1; ++y) {
            const int32_t row = y * w;
            for (int32_t x = 1; x < w - 1; ++x) {
                const int32_t idx = row + x;
                ctx->u[idx] = ctx->r[idx] + beta * ctx->u[idx];
            }
        }
        rs_old = rs_new;
    }
}

static void hv_solve_linear_bicgstab(HvIceFlowCtx* ctx) {
    const int32_t w = ctx->p.width;
    const int32_t h = ctx->p.height;
    const double lo = (double)ctx->p.min_h;
    const double hi = (double)ctx->p.max_h;
    const double tol_sq = (double)ctx->p.tol * (double)ctx->p.tol;

    hv_apply_A(ctx, ctx->h_work_d, ctx->v);
    double r_sq = 0.0;
    for (int32_t y = 1; y < h - 1; ++y) {
        const int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            const int32_t idx = row + x;
            const double ri = ctx->rhs[idx] - ctx->v[idx];
            ctx->r[idx] = ri;
            ctx->r0[idx] = ri;
            ctx->u[idx] = ri;
            ctx->v[idx] = 0.0;
            r_sq += ri * ri;
        }
    }

    if (r_sq <= tol_sq) return;

    double rho_old = 1.0, alpha = 1.0, omega_b = 1.0;

    for (int32_t it = 0; it < ctx->p.linear_iters; ++it) {
        const double rho_new = hv_dot_prod(ctx, ctx->r0, ctx->r);
        if (fabs(rho_new) <= 1e-30) break;

        if (it > 0) {
            const double beta = (rho_new / rho_old) * (alpha / omega_b);
            for (int32_t y = 1; y < h - 1; ++y) {
                const int32_t row = y * w;
                for (int32_t x = 1; x < w - 1; ++x) {
                    const int32_t idx = row + x;
                    ctx->u[idx] = ctx->r[idx] + beta * (ctx->u[idx] - omega_b * ctx->v[idx]);
                }
            }
        }

        hv_apply_A(ctx, ctx->u, ctx->v);
        const double r0v = hv_dot_prod(ctx, ctx->r0, ctx->v);
        if (fabs(r0v) <= 1e-30) break;
        alpha = rho_new / r0v;

        double s_sq = 0.0;
        for (int32_t y = 1; y < h - 1; ++y) {
            const int32_t row = y * w;
            for (int32_t x = 1; x < w - 1; ++x) {
                const int32_t idx = row + x;
                const double si = ctx->r[idx] - alpha * ctx->v[idx];
                ctx->q[idx] = si;
                s_sq += si * si;
            }
        }

        if (s_sq <= tol_sq) {
            for (int32_t y = 1; y < h - 1; ++y) {
                const int32_t row = y * w;
                for (int32_t x = 1; x < w - 1; ++x) {
                    const int32_t idx = row + x;
                    ctx->h_work_d[idx] = hv_clampd(ctx->h_work_d[idx] + alpha * ctx->u[idx], lo, hi);
                }
            }
            break;
        }

        hv_apply_A(ctx, ctx->q, ctx->t);
        const double tt = hv_dot_prod(ctx, ctx->t, ctx->t);
        if (tt <= 1e-30) break;
        omega_b = hv_dot_prod(ctx, ctx->t, ctx->q) / tt;
        if (fabs(omega_b) <= 1e-30) break;

        double next_r_sq = 0.0;
        for (int32_t y = 1; y < h - 1; ++y) {
            const int32_t row = y * w;
            for (int32_t x = 1; x < w - 1; ++x) {
                const int32_t idx = row + x;
                const double next_h = ctx->h_work_d[idx] + alpha * ctx->u[idx] + omega_b * ctx->q[idx];
                ctx->h_work_d[idx] = hv_clampd(next_h, lo, hi);
                const double ri = ctx->q[idx] - omega_b * ctx->t[idx];
                ctx->r[idx] = ri;
                next_r_sq += ri * ri;
            }
        }

        if (next_r_sq <= tol_sq) break;
        rho_old = rho_new;
    }
}

// Đồng bộ H, S = z + H và \nabla S ra các FloatMatrix đầu ra
static void hv_sync_outputs_to_float_grid(HvIceFlowCtx* ctx) {
    const int32_t w = ctx->p.width;
    const int32_t h = ctx->p.height;
    const size_t count = (size_t)w * (size_t)h;

    for (size_t i = 0; i < count; ++i) {
        ctx->grid.h.data[i] = (float)ctx->h_curr_d[i];
        ctx->grid.s.data[i] = (float)(ctx->z_d[i] + ctx->h_curr_d[i]);
    }

    mat_clamp(&ctx->grid.h, ctx->p.min_h, ctx->p.max_h);
    mat_fill(&ctx->grid.grad_x, 0.0f);
    mat_fill(&ctx->grid.grad_y, 0.0f);

    const float inv_2dx = 0.5f / ctx->p.dx;
    const float inv_2dy = 0.5f / ctx->p.dy;
    const float* s_ptr = ctx->grid.s.data;

    for (int32_t y = 1; y < h - 1; ++y) {
        const int32_t row = y * w;
        for (int32_t x = 1; x < w - 1; ++x) {
            const int32_t idx = row + x;
            ctx->grid.grad_x.data[idx] = (s_ptr[idx + 1] - s_ptr[idx - 1]) * inv_2dx;
            ctx->grid.grad_y.data[idx] = (s_ptr[idx + w] - s_ptr[idx - w]) * inv_2dy;
        }
    }
}

int32_t hv_ice_flow_run_sync(HvIceFlowCtx* ctx) {
    if (!ctx) return -1;
    const int32_t w = ctx->p.width;
    const int32_t h = ctx->p.height;
    if (w < 3 || h < 3) return -2;

    const size_t count = (size_t)w * (size_t)h;
    const HvIceSolverKind solver = hv_ice_flow_normalize_flags(&ctx->p.solver_flags);
    ctx->p.active_solver = solver;

    memcpy(ctx->h_work_d, ctx->h_curr_d, count * sizeof(double));

    for (int32_t k = 0; k < ctx->p.picard_iters; ++k) {
        hv_compute_diffusivity_glen3(ctx);
        hv_assemble_implicit_system(ctx);

        switch (solver) {
            case ICE_SOLVER_CG:
                hv_solve_linear_cg(ctx);
                break;
            case ICE_SOLVER_BICGSTAB:
                hv_solve_linear_bicgstab(ctx);
                break;
            case ICE_SOLVER_SOR:
            default:
                hv_solve_linear_sor(ctx);
                break;
        }
    }

    memcpy(ctx->h_curr_d, ctx->h_work_d, count * sizeof(double));
    hv_sync_outputs_to_float_grid(ctx);
    return 0;
}

static void* hv_iceflow_worker_fn(TaskHandle* self, void* arg) {
    (void)self;
    HvIceFlowCtx* ctx = (HvIceFlowCtx*)arg;
    ST(&ctx->last_status, 1, memory_order_release);
    int32_t rc = hv_ice_flow_run_sync(ctx);
    ST(&ctx->last_status, (rc == 0) ? 2 : -1, memory_order_release);
    return NULL;
}

bool hv_ffi_iceflow_submit_async(HvIceFlowCtx* ctx) {
    if (!ctx || !ctx->pool) return false;
    TaskHandle* task = pool_create_task_ex(
        ctx->pool,
        hv_iceflow_worker_fn,
        ctx,
        TASK_PRIO_HIGH,
        CORE_TYPE_PCORE
    );
    if (!task) return false;
    ST(&ctx->last_status, 1, memory_order_release);
    pool_submit_task(task, &ctx->job_counter, NULL);
    return true;
}

bool hv_ffi_iceflow_poll_done(const HvIceFlowCtx* ctx) {
    if (!ctx) return true;
    return LD(&ctx->job_counter, memory_order_acquire) <= 0;
}

void hv_ffi_iceflow_wait_done(HvIceFlowCtx* ctx) {
    if (!ctx) return;
    pool_wait(&ctx->job_counter);
}

void hv_ffi_iceflow_read_outputs(
    const HvIceFlowCtx* ctx,
    float* h_out,
    float* s_out,
    float* grad_x_out,
    float* grad_y_out
) {
    if (!ctx) return;
    const size_t bytes = (size_t)ctx->p.width * (size_t)ctx->p.height * sizeof(float);
    if (h_out)      memcpy(h_out, ctx->grid.h.data, bytes);
    if (s_out)      memcpy(s_out, ctx->grid.s.data, bytes);
    if (grad_x_out) memcpy(grad_x_out, ctx->grid.grad_x.data, bytes);
    if (grad_y_out) memcpy(grad_y_out, ctx->grid.grad_y.data, bytes);
}

void hv_ffi_iceflow_extract_subgrid(
    const HvIceFlowCtx* ctx,
    int32_t field_selector,
    float* dest_data,
    int32_t dest_width,
    int32_t dest_height,
    int32_t dest_x,
    int32_t dest_y,
    int32_t src_x,
    int32_t src_y,
    int32_t width,
    int32_t height
) {
    if (!ctx || !dest_data || width <= 0 || height <= 0) return;

    const FloatMatrix* src = &ctx->grid.h;
    if (field_selector == 1) src = &ctx->grid.s;
    else if (field_selector == 2) src = &ctx->grid.grad_x;
    else if (field_selector == 3) src = &ctx->grid.grad_y;

    FloatMatrix dest = { .data = dest_data, .width = dest_width, .height = dest_height };
    mat_copy_rect(&dest, dest_x, dest_y, src, src_x, src_y, width, height);
}

void hv_ffi_iceflow_destroy(HvIceFlowCtx* ctx) {
    if (!ctx) return;
    hv_ffi_iceflow_wait_done(ctx);
    if (ctx->ffi_ctx) {
        ffi_bridge_free_context(ctx->ffi_ctx);
        ctx->ffi_ctx = NULL;
    }
    hv_free_ctx_buffers(ctx);
    hv_aligned_free(ctx);
}

static void* hv_abr_aligned_alloc(size_t align, size_t size) {
    if (size == 0) size = align;
#if defined(_WIN32) || defined(_WIN64)
    return _aligned_malloc(size, align);
#else
    size_t padded = ((size + align - 1) / align) * align;
    return aligned_alloc(align, padded);
#endif
}

static void hv_abr_aligned_free(void* ptr) {
    if (!ptr) return;
#if defined(_WIN32) || defined(_WIN64)
    _aligned_free(ptr);
#else
    free(ptr);
#endif
}

void hv_abrasion_default_params(HvAbrasionParams* p, int32_t width, int32_t height) {
    if (!p) return;
    memset(p, 0, sizeof(*p));
    p->width = width;
    p->height = height;
    p->picard_iters = 1;
    p->dx = 1.0f;
    p->dy = 1.0f;
    p->dt = 0.05f;
    p->k_abr = 1e-7f;
    p->c_default = 0.1f;
    p->rho_ice = 917.0f;
    p->gravity = 9.81f;
    p->p_water_default = 0.0f;
    p->sigma_crit = 5e6f;
    p->sliding_coeff = 1e-6f;
    p->sliding_exp_m = 2.5f;
    p->accumulate_dt = false;
}

HvAbrasionCtx* hv_ffi_abrasion_create(
    Thrd* pool,
    int32_t width,
    int32_t height,
    int32_t picard_iters,
    float dx,
    float dy,
    float dt,
    float k_abr,
    float c_default,
    float rho_ice,
    float gravity,
    float p_water_default,
    float sigma_crit,
    float sliding_coeff,
    float sliding_exp_m,
    bool accumulate_dt
) {
    if (width <= 0 || height <= 0) return NULL;

    HvAbrasionCtx* ctx = (HvAbrasionCtx*)hv_abr_aligned_alloc(CL, sizeof(HvAbrasionCtx));
    if (!ctx) return NULL;
    memset(ctx, 0, sizeof(HvAbrasionCtx));

    hv_abrasion_default_params(&ctx->p, width, height);
    ctx->p.picard_iters = (picard_iters > 0) ? picard_iters : 1;
    ctx->p.dx = (dx > 1e-6f) ? dx : 1.0f;
    ctx->p.dy = (dy > 1e-6f) ? dy : ctx->p.dx;
    ctx->p.dt = (dt >= 0.0f) ? dt : 0.0f;
    ctx->p.k_abr = fmaxf(0.0f, k_abr);
    ctx->p.c_default = nu_clamp(c_default, 0.0f, 1.0f);
    ctx->p.rho_ice = (rho_ice > 0.0f) ? rho_ice : 917.0f;
    ctx->p.gravity = (gravity > 0.0f) ? gravity : 9.81f;
    ctx->p.p_water_default = fmaxf(0.0f, p_water_default);
    ctx->p.sigma_crit = (sigma_crit > 1e-6f) ? sigma_crit : 5e6f;
    ctx->p.sliding_coeff = fmaxf(0.0f, sliding_coeff);
    ctx->p.sliding_exp_m = (sliding_exp_m > 0.0f) ? sliding_exp_m : 2.5f;
    ctx->p.accumulate_dt = accumulate_dt;

    ctx->pool = pool;
    IN(&ctx->job_counter, 0);
    IN(&ctx->last_status, 0);
    return ctx;
}

void hv_ffi_abrasion_bind_buffers(
    HvAbrasionCtx* ctx,
    const float* u_s_arr,
    const float* c_arr,
    const float* h_ice_arr,
    const float* z_bed_arr,
    const float* p_water_arr,
    const float* sigma_crit_arr,
    float* f_factor_out,
    float* e_abr_out
) {
    if (!ctx) return;
    ctx->bufs.u_s_arr = u_s_arr;
    ctx->bufs.c_arr = c_arr;
    ctx->bufs.h_ice_arr = h_ice_arr;
    ctx->bufs.z_bed_arr = z_bed_arr;
    ctx->bufs.p_water_arr = p_water_arr;
    ctx->bufs.sigma_crit_arr = sigma_crit_arr;
    ctx->bufs.f_factor_out = f_factor_out;
    ctx->bufs.e_abr_out = e_abr_out;
}

typedef struct HvAbrasionRangeCtx {
    const HvAbrasionParams* p;
    const HvAbrasionBuffers* b;
} HvAbrasionRangeCtx;

static float hv_eval_cell_sliding_u_s(
    const HvAbrasionParams* p,
    const HvAbrasionBuffers* b,
    int32_t x,
    int32_t y,
    int32_t idx
) {
    if (b->u_s_arr != NULL) {
        return fmaxf(0.0f, b->u_s_arr[idx]);
    }
    if (b->h_ice_arr == NULL || p->sliding_coeff <= 0.0f) {
        return 0.0f;
    }

    const int32_t w = p->width;
    const int32_t h = p->height;
    const float h_val = fmaxf(0.0f, b->h_ice_arr[idx]);
    if (h_val <= 0.0f || w < 3 || h < 3 || x <= 0 || x >= w - 1 || y <= 0 || y >= h - 1) {
        return 0.0f;
    }

    const float zw = b->z_bed_arr ? b->z_bed_arr[idx - 1] : 0.0f;
    const float ze = b->z_bed_arr ? b->z_bed_arr[idx + 1] : 0.0f;
    const float zs = b->z_bed_arr ? b->z_bed_arr[idx - w] : 0.0f;
    const float zn = b->z_bed_arr ? b->z_bed_arr[idx + w] : 0.0f;

    const float sw = zw + b->h_ice_arr[idx - 1];
    const float se = ze + b->h_ice_arr[idx + 1];
    const float ss = zs + b->h_ice_arr[idx - w];
    const float sn = zn + b->h_ice_arr[idx + w];

    const float ds_dx = (se - sw) / (2.0f * p->dx);
    const float ds_dy = (sn - ss) / (2.0f * p->dy);
    const float grad_s = sqrtf(ds_dx * ds_dx + ds_dy * ds_dy);

    const float tau_d = p->rho_ice * p->gravity * h_val * grad_s;
    if (tau_d <= 0.0f) return 0.0f;
    return p->sliding_coeff * powf(tau_d, p->sliding_exp_m);
}

static void hv_abrasion_range_worker(ParallelRange* range) {
    if (!range || !range->user_data) return;
    const HvAbrasionRangeCtx* rctx = (const HvAbrasionRangeCtx*)range->user_data;
    const HvAbrasionParams* p = rctx->p;
    const HvAbrasionBuffers* b = rctx->b;

    const int32_t w = p->width;
    const int32_t y0 = (int32_t)range->start_idx;
    const int32_t y1 = (int32_t)range->end_idx;

    for (int32_t y = y0; y < y1; ++y) {
        const int32_t row = y * w;
        for (int32_t x = 0; x < w; ++x) {
            const int32_t idx = row + x;

            // c trong [0..1], \sigma_n = \rho_i g H - p_w
            const float c_val = b->c_arr ? nu_clamp(b->c_arr[idx], 0.0f, 1.0f) : p->c_default;
            const float h_val = b->h_ice_arr ? fmaxf(0.0f, b->h_ice_arr[idx]) : 0.0f;
            const float pw_val = b->p_water_arr ? fmaxf(0.0f, b->p_water_arr[idx]) : p->p_water_default;
            const float sigma_n = p->rho_ice * p->gravity * h_val - pw_val;
            const float sigma_crit = b->sigma_crit_arr ? fmaxf(1e-6f, b->sigma_crit_arr[idx]) : p->sigma_crit;

            // (1 - \sigma_n / \sigma_crit)^+ = max(0, 1 - \sigma_n / \sigma_crit)
            const float relief_pos = fmaxf(0.0f, 1.0f - (sigma_n / sigma_crit));
            const float f_k = p->k_abr * c_val * relief_pos;

            if (b->f_factor_out != NULL) {
                b->f_factor_out[idx] = f_k;
            }

            const float u_s = hv_eval_cell_sliding_u_s(p, b, x, y, idx);
            const float e_dot = f_k * u_s;
            b->e_abr_out[idx] = p->accumulate_dt ? (e_dot * p->dt) : e_dot;
        }
    }
}

int32_t hv_abrasion_run_sync(HvAbrasionCtx* ctx) {
    if (!ctx || !ctx->bufs.e_abr_out) return -1;
    const int32_t w = ctx->p.width;
    const int32_t h = ctx->p.height;
    if (w <= 0 || h <= 0) return -2;

    HvAbrasionRangeCtx rctx = { .p = &ctx->p, .b = &ctx->bufs };

    for (int32_t k = 0; k < ctx->p.picard_iters; ++k) {
        if (ctx->pool != NULL) {
            pool_pde_parallel(ctx->pool, (size_t)h, hv_abrasion_range_worker, &rctx);
        } else {
            ParallelRange r = {
                .start_idx = 0,
                .end_idx = (size_t)h,
                .thread_id = 0,
                .user_data = &rctx,
                .pool = NULL
            };
            hv_abrasion_range_worker(&r);
        }
    }
    return 0;
}

static void* hv_abrasion_worker_task(TaskHandle* self, void* arg) {
    (void)self;
    HvAbrasionCtx* ctx = (HvAbrasionCtx*)arg;
    ST(&ctx->last_status, 1, memory_order_release);
    // Chạy vòng lặp trực tiếp bên trong task (không gọi pool_pde_parallel lồng nhau trong worker)
    HvAbrasionRangeCtx rctx = { .p = &ctx->p, .b = &ctx->bufs };
    ParallelRange r = {
        .start_idx = 0,
        .end_idx = (size_t)ctx->p.height,
        .thread_id = 0,
        .user_data = &rctx,
        .pool = NULL
    };
    for (int32_t k = 0; k < ctx->p.picard_iters; ++k) {
        hv_abrasion_range_worker(&r);
    }
    ST(&ctx->last_status, 2, memory_order_release);
    return NULL;
}

bool hv_ffi_abrasion_submit_async(HvAbrasionCtx* ctx) {
    if (!ctx || !ctx->pool || !ctx->bufs.e_abr_out) return false;
    TaskHandle* task = pool_create_task_ex(
        ctx->pool,
        hv_abrasion_worker_task,
        ctx,
        TASK_PRIO_NORMAL,
        CORE_TYPE_PCORE
    );
    if (!task) return false;
    ST(&ctx->last_status, 1, memory_order_release);
    pool_submit_task(task, &ctx->job_counter, NULL);
    return true;
}

bool hv_ffi_abrasion_poll_done(const HvAbrasionCtx* ctx) {
    if (!ctx) return true;
    return LD(&ctx->job_counter, memory_order_acquire) <= 0;
}

void hv_ffi_abrasion_wait_done(HvAbrasionCtx* ctx) {
    if (!ctx) return;
    pool_wait(&ctx->job_counter);
}

void hv_ffi_abrasion_destroy(HvAbrasionCtx* ctx) {
    if (!ctx) return;
    hv_ffi_abrasion_wait_done(ctx);
    hv_abr_aligned_free(ctx);
}

static void* hv_quarry_aligned_alloc(size_t alignment, size_t size) {
    if (size == 0) return NULL;
    size_t aligned_size = (size + alignment - 1) & ~(alignment - 1);
#if defined(_WIN32) || defined(_WIN64)
    return _aligned_malloc(aligned_size, alignment);
#else
    return aligned_alloc(alignment, aligned_size);
#endif
}

static void hv_quarry_aligned_free(void* ptr) {
    if (!ptr) return;
#if defined(_WIN32) || defined(_WIN64)
    _aligned_free(ptr);
#else
    free(ptr);
#endif
}

static inline float hv_quarry_clamp_f(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline float hv_quarry_pow_gamma(float ratio, float gamma) {
    if (ratio <= 0.0f) return 0.0f;
    if (gamma == 1.0f) return ratio;
    if (gamma == 0.5f) return fm_sqrt(ratio);
    return powf(ratio, gamma);
}

static inline double hv_quarry_harmonic_kh(float a, float b) {
    if (a <= 0.0f || b <= 0.0f) return 0.0;
    double da = (double)a;
    double db = (double)b;
    return (2.0 * da * db) / (da + db);
}

// Giải hệ tam đường chéo 3x3 cho 1 cột (z = 0, 1, 2) bằng thuật toán Thomas
static inline void hv_quarry_thomas3(
    double c0, double u0,
    double d1, double c1, double u1,
    double d2, double c2,
    double b0, double b1, double b2,
    double* out0, double* out1, double* out2
) {
    double w1 = (fabs(c0) > 1e-18) ? (d1 / c0) : 0.0;
    double c1p = c1 - w1 * u0;
    double b1p = b1 - w1 * b0;

    double w2 = (fabs(c1p) > 1e-18) ? (d2 / c1p) : 0.0;
    double c2p = c2 - w2 * u1;
    double b2p = b2 - w2 * b1p;

    double x2 = (fabs(c2p) > 1e-18) ? (b2p / c2p) : 0.0;
    double x1 = (fabs(c1p) > 1e-18) ? ((b1p - u1 * x2) / c1p) : 0.0;
    double x0 = (fabs(c0)  > 1e-18) ? ((b0  - u0 * x1) / c0)  : 0.0;

    *out0 = x0;
    *out1 = x1;
    *out2 = x2;
}

// =========================================================================
// CHUẨN HÓA CỜ BỘ GIẢI & CHẾ ĐỘ MA TRẬN ĐỘC QUYỀN
// =========================================================================
HvQuarrySolverKind hv_quarry_normalize_solver_flags(HvQuarrySolverFlags* flags) {
    if (!flags) return QUARRY_SOLVER_SOR_BLOCK_TRIDIAG;

    int count = (flags->use_sor_block_tridiag ? 1 : 0)
              + (flags->use_cg_block_jacobi ? 1 : 0)
              + (flags->use_bicgstab ? 1 : 0)
              + (flags->use_none ? 1 : 0);

    if (count != 1) {
        flags->use_sor_block_tridiag = true;
        flags->use_cg_block_jacobi = false;
        flags->use_bicgstab = false;
        flags->use_none = false;
        return QUARRY_SOLVER_SOR_BLOCK_TRIDIAG;
    }

    if (flags->use_sor_block_tridiag) return QUARRY_SOLVER_SOR_BLOCK_TRIDIAG;
    if (flags->use_cg_block_jacobi)   return QUARRY_SOLVER_CG_BLOCK_JACOBI;
    if (flags->use_bicgstab)          return QUARRY_SOLVER_BICGSTAB;
    return QUARRY_SOLVER_NONE;
}

HvQuarrySolverKind hv_quarry_set_solver(HvQuarrySolverFlags* flags, HvQuarrySolverKind kind) {
    if (!flags) return QUARRY_SOLVER_SOR_BLOCK_TRIDIAG;
    flags->use_sor_block_tridiag = (kind == QUARRY_SOLVER_SOR_BLOCK_TRIDIAG);
    flags->use_cg_block_jacobi   = (kind == QUARRY_SOLVER_CG_BLOCK_JACOBI);
    flags->use_bicgstab          = (kind == QUARRY_SOLVER_BICGSTAB);
    flags->use_none              = (kind == QUARRY_SOLVER_NONE);
    return hv_quarry_normalize_solver_flags(flags);
}

HvQuarryMatrixMode hv_quarry_normalize_matrix_flags(HvQuarryMatrixFlags* flags) {
    if (!flags) return QUARRY_MATRIX_3D_MIXED_2D;

    int count = (flags->use_matrix_2d ? 1 : 0)
              + (flags->use_matrix_3d_mixed_2d ? 1 : 0);

    if (count != 1) {
        flags->use_matrix_2d = false;
        flags->use_matrix_3d_mixed_2d = true;
        return QUARRY_MATRIX_3D_MIXED_2D;
    }

    return flags->use_matrix_2d ? QUARRY_MATRIX_2D_ONLY : QUARRY_MATRIX_3D_MIXED_2D;
}

HvQuarryMatrixMode hv_quarry_set_matrix_mode(HvQuarryMatrixFlags* flags, HvQuarryMatrixMode mode) {
    if (!flags) return QUARRY_MATRIX_3D_MIXED_2D;
    flags->use_matrix_2d = (mode == QUARRY_MATRIX_2D_ONLY);
    flags->use_matrix_3d_mixed_2d = (mode == QUARRY_MATRIX_3D_MIXED_2D);
    return hv_quarry_normalize_matrix_flags(flags);
}

void hv_quarry_default_params(HvQuarryParams* params, int32_t width, int32_t height) {
    if (!params) return;
    memset(params, 0, sizeof(HvQuarryParams));
    params->width = width;
    params->height = height;
    params->picard_iters = 2;
    params->linear_iters = 48;

    params->dx = 1.0f;
    params->dy = 1.0f;
    params->dz = 1.0f;
    params->dt = 0.05f;

    params->k_q = 1.0e-4f;
    params->gamma = HV_QUARRY_DEFAULT_GAMMA;
    params->rho_ice = HV_QUARRY_DEFAULT_RHO_ICE;
    params->rho_water = HV_QUARRY_DEFAULT_RHO_WATER;
    params->gravity = HV_QUARRY_DEFAULT_GRAVITY;

    params->alpha_roughness = 0.2f;
    params->h_cav_default = 0.05f;
    params->k_h_default = 1.0e-3f;
    params->p_eff_floor = HV_QUARRY_DEFAULT_PEFF_MIN;
    params->h_cav_min = HV_QUARRY_DEFAULT_HCAV_MIN;

    params->omega_sor = HV_QUARRY_DEFAULT_OMEGA_SOR;
    params->tol = HV_QUARRY_DEFAULT_TOL;
    params->accumulate_dt = false;

    params->active_solver = hv_quarry_set_solver(&params->solver_flags, QUARRY_SOLVER_SOR_BLOCK_TRIDIAG);
    params->active_matrix_mode = hv_quarry_set_matrix_mode(&params->matrix_flags, QUARRY_MATRIX_3D_MIXED_2D);
}

// =========================================================================
// CẤP PHÁT & GIẢI PHÓNG BỘ ĐỆM NỘI BỘ
// =========================================================================
static bool hv_quarry_alloc_stencil7(HvQuarryStencil7* st, int32_t count3d) {
    size_t bytes = (size_t)count3d * sizeof(double);
    st->count = count3d;
    st->c = (double*)hv_quarry_aligned_alloc(CL, bytes);
    st->w = (double*)hv_quarry_aligned_alloc(CL, bytes);
    st->e = (double*)hv_quarry_aligned_alloc(CL, bytes);
    st->s = (double*)hv_quarry_aligned_alloc(CL, bytes);
    st->n = (double*)hv_quarry_aligned_alloc(CL, bytes);
    st->d = (double*)hv_quarry_aligned_alloc(CL, bytes);
    st->u = (double*)hv_quarry_aligned_alloc(CL, bytes);
    if (!st->c || !st->w || !st->e || !st->s || !st->n || !st->d || !st->u) {
        return false;
    }
    memset(st->c, 0, bytes);
    memset(st->w, 0, bytes);
    memset(st->e, 0, bytes);
    memset(st->s, 0, bytes);
    memset(st->n, 0, bytes);
    memset(st->d, 0, bytes);
    memset(st->u, 0, bytes);
    return true;
}

static void hv_quarry_free_stencil7(HvQuarryStencil7* st) {
    if (!st) return;
    hv_quarry_aligned_free(st->c);
    hv_quarry_aligned_free(st->w);
    hv_quarry_aligned_free(st->e);
    hv_quarry_aligned_free(st->s);
    hv_quarry_aligned_free(st->n);
    hv_quarry_aligned_free(st->d);
    hv_quarry_aligned_free(st->u);
    memset(st, 0, sizeof(HvQuarryStencil7));
}

static bool hv_quarry_ensure_krylov_buffers(HvQuarryCtx* ctx) {
    if (!ctx) return false;
    const size_t d3_bytes = (size_t)ctx->A_mat.count * sizeof(double);

    if (!ctx->r)      ctx->r      = (double*)hv_quarry_aligned_alloc(CL, d3_bytes);
    if (!ctx->z_prec) ctx->z_prec = (double*)hv_quarry_aligned_alloc(CL, d3_bytes);
    if (!ctx->p_vec)  ctx->p_vec  = (double*)hv_quarry_aligned_alloc(CL, d3_bytes);
    if (!ctx->q_vec)  ctx->q_vec  = (double*)hv_quarry_aligned_alloc(CL, d3_bytes);
    if (!ctx->r || !ctx->z_prec || !ctx->p_vec || !ctx->q_vec) return false;

    if (ctx->p.active_solver == QUARRY_SOLVER_BICGSTAB) {
        if (!ctx->r0)    ctx->r0    = (double*)hv_quarry_aligned_alloc(CL, d3_bytes);
        if (!ctx->v_vec) ctx->v_vec = (double*)hv_quarry_aligned_alloc(CL, d3_bytes);
        if (!ctx->s_vec) ctx->s_vec = (double*)hv_quarry_aligned_alloc(CL, d3_bytes);
        if (!ctx->t_vec) ctx->t_vec = (double*)hv_quarry_aligned_alloc(CL, d3_bytes);
        if (!ctx->r0 || !ctx->v_vec || !ctx->s_vec || !ctx->t_vec) return false;
    }
    return true;
}

static void hv_quarry_free_buffers(HvQuarryCtx* ctx) {
    if (!ctx) return;

    fmat3_destroy(&ctx->pw_3d);
    fmat3_destroy(&ctx->pw_prev_3d);
    fmat3_destroy(&ctx->kh_3d);
    fmat3_destroy(&ctx->melt_3d);
    fmat3_destroy(&ctx->drain_3d);

    hv_quarry_aligned_free(ctx->mat_dpw.data);
    hv_quarry_aligned_free(ctx->mat_peff.data);
    hv_quarry_aligned_free(ctx->mat_g_factor.data);
    hv_quarry_aligned_free(ctx->mat_eq.data);

    hv_quarry_free_stencil7(&ctx->A_mat);
    hv_quarry_aligned_free(ctx->x_sol);
    hv_quarry_aligned_free(ctx->rhs);
    hv_quarry_aligned_free(ctx->r);
    hv_quarry_aligned_free(ctx->r0);
    hv_quarry_aligned_free(ctx->z_prec);
    hv_quarry_aligned_free(ctx->p_vec);
    hv_quarry_aligned_free(ctx->q_vec);
    hv_quarry_aligned_free(ctx->v_vec);
    hv_quarry_aligned_free(ctx->s_vec);
    hv_quarry_aligned_free(ctx->t_vec);
}

static void hv_quarry_fill_3d(FloatMatrix3* m, float value) {
    if (!m || !m->data) return;
    for (size_t i = 0; i < m->element_count; ++i) {
        m->data[i] = value;
    }
}

HvQuarryCtx* hv_ffi_quarry_create(
    Thrd* pool,
    int32_t width,
    int32_t height,
    int32_t picard_iters,
    int32_t linear_iters,
    float dx,
    float dy,
    float dz,
    float dt,
    float k_q,
    float gamma,
    float rho_ice,
    float rho_water,
    float gravity,
    float alpha_roughness,
    float h_cav_default,
    float k_h_default,
    float p_eff_floor,
    float omega_sor,
    float tol,
    bool accumulate_dt,
    bool use_matrix_2d,
    bool use_matrix_3d_mixed_2d,
    bool use_sor_block_tridiag,
    bool use_cg_block_jacobi,
    bool use_bicgstab,
    bool use_none
) {
    if (width <= 0 || height <= 0) return NULL;

    HvQuarryCtx* ctx = (HvQuarryCtx*)hv_quarry_aligned_alloc(CL, sizeof(HvQuarryCtx));
    if (!ctx) return NULL;
    memset(ctx, 0, sizeof(HvQuarryCtx));

    hv_quarry_default_params(&ctx->p, width, height);
    ctx->p.picard_iters    = (picard_iters > 0) ? picard_iters : 1;
    ctx->p.linear_iters    = (linear_iters > 0) ? linear_iters : 1;
    ctx->p.dx              = (dx > 1e-6f) ? dx : 1.0f;
    ctx->p.dy              = (dy > 1e-6f) ? dy : ctx->p.dx;
    ctx->p.dz              = (dz > 1e-6f) ? dz : 1.0f;
    ctx->p.dt              = (dt >= 0.0f) ? dt : 0.0f;
    ctx->p.k_q             = fmaxf(0.0f, k_q);
    ctx->p.gamma           = hv_quarry_clamp_f(gamma > 0.0f ? gamma : HV_QUARRY_DEFAULT_GAMMA, 0.0f, 4.0f);
    ctx->p.rho_ice         = (rho_ice > 0.0f) ? rho_ice : HV_QUARRY_DEFAULT_RHO_ICE;
    ctx->p.rho_water       = (rho_water > 0.0f) ? rho_water : HV_QUARRY_DEFAULT_RHO_WATER;
    ctx->p.gravity         = (gravity > 0.0f) ? gravity : HV_QUARRY_DEFAULT_GRAVITY;
    ctx->p.alpha_roughness = fmaxf(0.0f, alpha_roughness);
    ctx->p.h_cav_default   = fmaxf(0.0f, h_cav_default);
    ctx->p.k_h_default     = fmaxf(0.0f, k_h_default);
    ctx->p.p_eff_floor     = (p_eff_floor > 1e-3f) ? p_eff_floor : HV_QUARRY_DEFAULT_PEFF_MIN;
    ctx->p.omega_sor       = (omega_sor > 0.0f && omega_sor < 2.0f) ? omega_sor : HV_QUARRY_DEFAULT_OMEGA_SOR;
    ctx->p.tol             = (tol > 0.0f) ? tol : HV_QUARRY_DEFAULT_TOL;
    ctx->p.accumulate_dt   = accumulate_dt;

    ctx->p.matrix_flags.use_matrix_2d = use_matrix_2d;
    ctx->p.matrix_flags.use_matrix_3d_mixed_2d = use_matrix_3d_mixed_2d;
    ctx->p.active_matrix_mode = hv_quarry_normalize_matrix_flags(&ctx->p.matrix_flags);

    ctx->p.solver_flags.use_sor_block_tridiag = use_sor_block_tridiag;
    ctx->p.solver_flags.use_cg_block_jacobi = use_cg_block_jacobi;
    ctx->p.solver_flags.use_bicgstab = use_bicgstab;
    ctx->p.solver_flags.use_none = use_none;
    ctx->p.active_solver = hv_quarry_normalize_solver_flags(&ctx->p.solver_flags);

    ctx->pool = pool;
    INI(&ctx->job_counter, 0);
    INI(&ctx->last_status, 0);

    const uint32_t ux = (uint32_t)width;
    const uint32_t uy = (uint32_t)height;
    const int32_t count2d = width * height;
    const int32_t count3d = count2d * HV_QUARRY_NUM_LAYERS;
    const size_t f2_bytes = (size_t)count2d * sizeof(float);
    const size_t d3_bytes = (size_t)count3d * sizeof(double);

    ctx->pw_3d      = fmat3_create(ux, uy, HV_QUARRY_NUM_LAYERS);
    ctx->pw_prev_3d = fmat3_create(ux, uy, HV_QUARRY_NUM_LAYERS);
    ctx->kh_3d      = fmat3_create(ux, uy, HV_QUARRY_NUM_LAYERS);
    ctx->melt_3d    = fmat3_create(ux, uy, HV_QUARRY_NUM_LAYERS);
    ctx->drain_3d   = fmat3_create(ux, uy, HV_QUARRY_NUM_LAYERS);

    if (!ctx->pw_3d.data || !ctx->pw_prev_3d.data || !ctx->kh_3d.data ||
        !ctx->melt_3d.data || !ctx->drain_3d.data) {
        hv_quarry_free_buffers(ctx);
        hv_quarry_aligned_free(ctx);
        return NULL;
    }

    hv_quarry_fill_3d(&ctx->kh_3d, ctx->p.k_h_default);

    ctx->mat_dpw      = (FloatMatrix){ .data = (float*)hv_quarry_aligned_alloc(CL, f2_bytes), .width = width, .height = height };
    ctx->mat_peff     = (FloatMatrix){ .data = (float*)hv_quarry_aligned_alloc(CL, f2_bytes), .width = width, .height = height };
    ctx->mat_g_factor = (FloatMatrix){ .data = (float*)hv_quarry_aligned_alloc(CL, f2_bytes), .width = width, .height = height };
    ctx->mat_eq       = (FloatMatrix){ .data = (float*)hv_quarry_aligned_alloc(CL, f2_bytes), .width = width, .height = height };

    if (!ctx->mat_dpw.data || !ctx->mat_peff.data || !ctx->mat_g_factor.data || !ctx->mat_eq.data) {
        hv_quarry_free_buffers(ctx);
        hv_quarry_aligned_free(ctx);
        return NULL;
    }

    memset(ctx->mat_dpw.data, 0, f2_bytes);
    memset(ctx->mat_peff.data, 0, f2_bytes);
    memset(ctx->mat_g_factor.data, 0, f2_bytes);
    memset(ctx->mat_eq.data, 0, f2_bytes);

    if (!hv_quarry_alloc_stencil7(&ctx->A_mat, count3d)) {
        hv_quarry_free_buffers(ctx);
        hv_quarry_aligned_free(ctx);
        return NULL;
    }

    ctx->x_sol = (double*)hv_quarry_aligned_alloc(CL, d3_bytes);
    ctx->rhs   = (double*)hv_quarry_aligned_alloc(CL, d3_bytes);
    if (!ctx->x_sol || !ctx->rhs) {
        hv_quarry_free_buffers(ctx);
        hv_quarry_aligned_free(ctx);
        return NULL;
    }
    memset(ctx->x_sol, 0, d3_bytes);
    memset(ctx->rhs,   0, d3_bytes);

    if (ctx->p.active_solver == QUARRY_SOLVER_CG_BLOCK_JACOBI ||
        ctx->p.active_solver == QUARRY_SOLVER_BICGSTAB) {
        if (!hv_quarry_ensure_krylov_buffers(ctx)) {
            hv_quarry_free_buffers(ctx);
            hv_quarry_aligned_free(ctx);
            return NULL;
        }
    }

    return ctx;
}

void hv_ffi_quarry_set_solver_flags(
    HvQuarryCtx* ctx,
    bool use_sor_block_tridiag,
    bool use_cg_block_jacobi,
    bool use_bicgstab,
    bool use_none
) {
    if (!ctx) return;
    ctx->p.solver_flags.use_sor_block_tridiag = use_sor_block_tridiag;
    ctx->p.solver_flags.use_cg_block_jacobi = use_cg_block_jacobi;
    ctx->p.solver_flags.use_bicgstab = use_bicgstab;
    ctx->p.solver_flags.use_none = use_none;
    ctx->p.active_solver = hv_quarry_normalize_solver_flags(&ctx->p.solver_flags);

    if (ctx->p.active_solver == QUARRY_SOLVER_CG_BLOCK_JACOBI ||
        ctx->p.active_solver == QUARRY_SOLVER_BICGSTAB) {
        if (!hv_quarry_ensure_krylov_buffers(ctx)) {
            ctx->p.active_solver = QUARRY_SOLVER_SOR_BLOCK_TRIDIAG;
            hv_quarry_set_solver(&ctx->p.solver_flags, QUARRY_SOLVER_SOR_BLOCK_TRIDIAG);
        }
    }
}

void hv_ffi_quarry_set_matrix_mode(
    HvQuarryCtx* ctx,
    bool use_matrix_2d,
    bool use_matrix_3d_mixed_2d
) {
    if (!ctx) return;
    ctx->p.matrix_flags.use_matrix_2d = use_matrix_2d;
    ctx->p.matrix_flags.use_matrix_3d_mixed_2d = use_matrix_3d_mixed_2d;
    ctx->p.active_matrix_mode = hv_quarry_normalize_matrix_flags(&ctx->p.matrix_flags);
}

void hv_ffi_quarry_bind_buffers(
    HvQuarryCtx* ctx,
    const float* u_s_arr,
    const float* h_ice_arr,
    const float* p_ice_arr,
    const float* p_water_arr,
    const float* h_cav_arr,
    const float* dpw_in_arr,
    const float* mask_arr,
    float* dpw_out,
    float* p_eff_out,
    float* g_factor_out,
    float* e_q_out
) {
    if (!ctx) return;
    ctx->bufs.u_s_arr = u_s_arr;
    ctx->bufs.h_ice_arr = h_ice_arr;
    ctx->bufs.p_ice_arr = p_ice_arr;
    ctx->bufs.p_water_arr = p_water_arr;
    ctx->bufs.h_cav_arr = h_cav_arr;
    ctx->bufs.dpw_in_arr = dpw_in_arr;
    ctx->bufs.mask_arr = mask_arr;
    ctx->bufs.dpw_out = dpw_out;
    ctx->bufs.p_eff_out = p_eff_out;
    ctx->bufs.g_factor_out = g_factor_out;
    ctx->bufs.e_q_out = e_q_out;
}

static FloatMatrix3* hv_quarry_select_3d_field(HvQuarryCtx* ctx, int32_t field_id) {
    switch (field_id) {
        case QUARRY_LAYER_PW_3D:    return &ctx->pw_3d;
        case QUARRY_LAYER_KH_3D:    return &ctx->kh_3d;
        case QUARRY_LAYER_MELT_3D:  return &ctx->melt_3d;
        case QUARRY_LAYER_DRAIN_3D: return &ctx->drain_3d;
        default: return NULL;
    }
}

int32_t hv_ffi_quarry_set_layer_data(
    HvQuarryCtx* ctx,
    int32_t field_id,
    int32_t layer_z,
    const float* layer_data_2d
) {
    if (!ctx || !layer_data_2d) return -1;
    if (layer_z < 0 || layer_z >= HV_QUARRY_NUM_LAYERS) return -2;
    FloatMatrix3* target = hv_quarry_select_3d_field(ctx, field_id);
    if (!target || !target->data) return -3;

    const size_t plane_elems = target->stride_z;
    float* dst = &target->data[fmat3_index(target, 0, 0, (uint32_t)layer_z)];
    memcpy(dst, layer_data_2d, plane_elems * sizeof(float));
    return 0;
}

int32_t hv_ffi_quarry_get_layer_data(
    const HvQuarryCtx* ctx,
    int32_t field_id,
    int32_t layer_z,
    float* out_layer_data_2d
) {
    if (!ctx || !out_layer_data_2d) return -1;
    if (layer_z < 0 || layer_z >= HV_QUARRY_NUM_LAYERS) return -2;
    const FloatMatrix3* src_mat = hv_quarry_select_3d_field((HvQuarryCtx*)ctx, field_id);
    if (!src_mat || !src_mat->data) return -3;

    const size_t plane_elems = src_mat->stride_z;
    const float* src = &src_mat->data[fmat3_index(src_mat, 0, 0, (uint32_t)layer_z)];
    memcpy(out_layer_data_2d, src, plane_elems * sizeof(float));
    return 0;
}

// =========================================================================
// PHẦN 3D: LẮP RÁP STENCIL 7-ĐIỂM (I - dt * L_3D(K_h)) & BỘ GIẢI
// =========================================================================
static void hv_quarry_assemble_3d_range(ParallelRange* range) {
    HvQuarryCtx* ctx = (HvQuarryCtx*)range->user_data;
    const int32_t w = ctx->p.width;
    const int32_t h = ctx->p.height;
    const double inv_dx2 = (double)ctx->p.dt / ((double)ctx->p.dx * (double)ctx->p.dx);
    const double inv_dy2 = (double)ctx->p.dt / ((double)ctx->p.dy * (double)ctx->p.dy);
    const double inv_dz2 = (double)ctx->p.dt / ((double)ctx->p.dz * (double)ctx->p.dz);
    const double dt = (double)ctx->p.dt;

    const int32_t y0 = (int32_t)range->start_idx;
    const int32_t y1 = (int32_t)range->end_idx;

    for (int32_t z = 0; z < HV_QUARRY_NUM_LAYERS; ++z) {
        for (int32_t y = y0; y < y1; ++y) {
            for (int32_t x = 0; x < w; ++x) {
                const size_t idx3 = fmat3_index(&ctx->pw_3d, (uint32_t)x, (uint32_t)y, (uint32_t)z);
                const float kh_c = fmaxf(0.0f, ctx->kh_3d.data[idx3]);

                double aw = 0.0, ae = 0.0, as = 0.0, an = 0.0, ad = 0.0, au = 0.0;
                if (x > 0) {
                    aw = inv_dx2 * hv_quarry_harmonic_kh(kh_c, fmaxf(0.0f, ctx->kh_3d.data[idx3 - 1]));
                }
                if (x < w - 1) {
                    ae = inv_dx2 * hv_quarry_harmonic_kh(kh_c, fmaxf(0.0f, ctx->kh_3d.data[idx3 + 1]));
                }
                if (y > 0) {
                    as = inv_dy2 * hv_quarry_harmonic_kh(kh_c, fmaxf(0.0f, ctx->kh_3d.data[idx3 - (size_t)w]));
                }
                if (y < h - 1) {
                    an = inv_dy2 * hv_quarry_harmonic_kh(kh_c, fmaxf(0.0f, ctx->kh_3d.data[idx3 + (size_t)w]));
                }
                if (z > 0) {
                    ad = inv_dz2 * hv_quarry_harmonic_kh(kh_c, fmaxf(0.0f, ctx->kh_3d.data[idx3 - ctx->kh_3d.stride_z]));
                }
                if (z < HV_QUARRY_NUM_LAYERS - 1) {
                    au = inv_dz2 * hv_quarry_harmonic_kh(kh_c, fmaxf(0.0f, ctx->kh_3d.data[idx3 + ctx->kh_3d.stride_z]));
                }

                ctx->A_mat.w[idx3] = aw;
                ctx->A_mat.e[idx3] = ae;
                ctx->A_mat.s[idx3] = as;
                ctx->A_mat.n[idx3] = an;
                ctx->A_mat.d[idx3] = ad;
                ctx->A_mat.u[idx3] = au;
                ctx->A_mat.c[idx3] = 1.0 + aw + ae + as + an + ad + au;

                double src_term = (double)ctx->melt_3d.data[idx3] - (double)ctx->drain_3d.data[idx3];
                ctx->rhs[idx3] = (double)ctx->pw_prev_3d.data[idx3] + dt * src_term;
                ctx->x_sol[idx3] = (double)ctx->pw_3d.data[idx3];
            }
        }
    }
}

typedef struct HvQuarrySorTask {
    HvQuarryCtx* ctx;
    int32_t color;
} HvQuarrySorTask;

static void hv_quarry_sor_block_tridiag_range(ParallelRange* range) {
    HvQuarrySorTask* st = (HvQuarrySorTask*)range->user_data;
    HvQuarryCtx* ctx = st->ctx;
    const int32_t color = st->color;
    const int32_t w = ctx->p.width;
    const int32_t h = ctx->p.height;
    const size_t stride_z = ctx->pw_3d.stride_z;
    const double omega = (double)ctx->p.omega_sor;

    const int32_t y0 = (int32_t)range->start_idx;
    const int32_t y1 = (int32_t)range->end_idx;

    for (int32_t y = y0; y < y1; ++y) {
        for (int32_t x = 0; x < w; ++x) {
            if (((x + y) & 1) != color) continue;

            const size_t i0 = (size_t)y * (size_t)w + (size_t)x;
            const size_t i1 = i0 + stride_z;
            const size_t i2 = i1 + stride_z;
            const size_t idx_arr[3] = { i0, i1, i2 };

            double b[3];
            for (int z = 0; z < 3; ++z) {
                const size_t idx3 = idx_arr[z];
                double rhs_z = ctx->rhs[idx3];
                if (x > 0)     rhs_z += ctx->A_mat.w[idx3] * ctx->x_sol[idx3 - 1];
                if (x < w - 1) rhs_z += ctx->A_mat.e[idx3] * ctx->x_sol[idx3 + 1];
                if (y > 0)     rhs_z += ctx->A_mat.s[idx3] * ctx->x_sol[idx3 - (size_t)w];
                if (y < h - 1) rhs_z += ctx->A_mat.n[idx3] * ctx->x_sol[idx3 + (size_t)w];
                b[z] = rhs_z;
            }

            double x0_new, x1_new, x2_new;
            hv_quarry_thomas3(
                ctx->A_mat.c[i0], -ctx->A_mat.u[i0],
                -ctx->A_mat.d[i1], ctx->A_mat.c[i1], -ctx->A_mat.u[i1],
                -ctx->A_mat.d[i2], ctx->A_mat.c[i2],
                b[0], b[1], b[2],
                &x0_new, &x1_new, &x2_new
            );

            ctx->x_sol[i0] = fmax(0.0, (1.0 - omega) * ctx->x_sol[i0] + omega * x0_new);
            ctx->x_sol[i1] = fmax(0.0, (1.0 - omega) * ctx->x_sol[i1] + omega * x1_new);
            ctx->x_sol[i2] = fmax(0.0, (1.0 - omega) * ctx->x_sol[i2] + omega * x2_new);
        }
    }
}

static void hv_quarry_matvec_3d(const HvQuarryCtx* ctx, const double* in_v, double* out_v) {
    const int32_t w = ctx->p.width;
    const int32_t h = ctx->p.height;
    const size_t stride_z = ctx->pw_3d.stride_z;

    for (int32_t z = 0; z < HV_QUARRY_NUM_LAYERS; ++z) {
        for (int32_t y = 0; y < h; ++y) {
            for (int32_t x = 0; x < w; ++x) {
                const size_t idx3 = (size_t)z * stride_z + (size_t)y * (size_t)w + (size_t)x;
                double val = ctx->A_mat.c[idx3] * in_v[idx3];
                if (x > 0)     val -= ctx->A_mat.w[idx3] * in_v[idx3 - 1];
                if (x < w - 1) val -= ctx->A_mat.e[idx3] * in_v[idx3 + 1];
                if (y > 0)     val -= ctx->A_mat.s[idx3] * in_v[idx3 - (size_t)w];
                if (y < h - 1) val -= ctx->A_mat.n[idx3] * in_v[idx3 + (size_t)w];
                if (z > 0)     val -= ctx->A_mat.d[idx3] * in_v[idx3 - stride_z];
                if (z < 2)     val -= ctx->A_mat.u[idx3] * in_v[idx3 + stride_z];
                out_v[idx3] = val;
            }
        }
    }
}

static void hv_quarry_apply_block_jacobi(const HvQuarryCtx* ctx, const double* r_in, double* z_out) {
    const int32_t w = ctx->p.width;
    const int32_t h = ctx->p.height;
    const size_t stride_z = ctx->pw_3d.stride_z;

    for (int32_t y = 0; y < h; ++y) {
        for (int32_t x = 0; x < w; ++x) {
            const size_t i0 = (size_t)y * (size_t)w + (size_t)x;
            const size_t i1 = i0 + stride_z;
            const size_t i2 = i1 + stride_z;

            hv_quarry_thomas3(
                ctx->A_mat.c[i0], -ctx->A_mat.u[i0],
                -ctx->A_mat.d[i1], ctx->A_mat.c[i1], -ctx->A_mat.u[i1],
                -ctx->A_mat.d[i2], ctx->A_mat.c[i2],
                r_in[i0], r_in[i1], r_in[i2],
                &z_out[i0], &z_out[i1], &z_out[i2]
            );
        }
    }
}

static double hv_quarry_dot(const double* a, const double* b, int32_t n) {
    double sum = 0.0;
    for (int32_t i = 0; i < n; ++i) {
        sum += a[i] * b[i];
    }
    return sum;
}

static void hv_quarry_clamp_nonneg_3d(double* v, int32_t n3) {
    for (int32_t i = 0; i < n3; ++i) {
        if (v[i] < 0.0) v[i] = 0.0;
    }
}

static void hv_quarry_solve_sor(HvQuarryCtx* ctx, bool allow_pde_parallel) {
    const int32_t h = ctx->p.height;
    for (int32_t iter = 0; iter < ctx->p.linear_iters; ++iter) {
        for (int32_t color = 0; color < 2; ++color) {
            HvQuarrySorTask task = { .ctx = ctx, .color = color };
            if (allow_pde_parallel && ctx->pool != NULL) {
                pool_pde_parallel(ctx->pool, (size_t)h, hv_quarry_sor_block_tridiag_range, &task);
            } else {
                ParallelRange rng = {
                    .start_idx = 0,
                    .end_idx = (size_t)h,
                    .thread_id = 0,
                    .user_data = &task,
                    .pool = NULL
                };
                hv_quarry_sor_block_tridiag_range(&rng);
            }
        }
    }
}

static void hv_quarry_solve_cg(HvQuarryCtx* ctx) {
    if (!hv_quarry_ensure_krylov_buffers(ctx)) return;
    const int32_t n3 = ctx->A_mat.count;

    hv_quarry_matvec_3d(ctx, ctx->x_sol, ctx->q_vec);
    for (int32_t i = 0; i < n3; ++i) {
        ctx->r[i] = ctx->rhs[i] - ctx->q_vec[i];
    }

    const double rhs_norm = sqrt(hv_quarry_dot(ctx->rhs, ctx->rhs, n3));
    const double tol_abs = (double)ctx->p.tol * fmax(1.0, rhs_norm);

    hv_quarry_apply_block_jacobi(ctx, ctx->r, ctx->z_prec);
    memcpy(ctx->p_vec, ctx->z_prec, (size_t)n3 * sizeof(double));
    double rz_old = hv_quarry_dot(ctx->r, ctx->z_prec, n3);

    for (int32_t iter = 0; iter < ctx->p.linear_iters; ++iter) {
        if (sqrt(hv_quarry_dot(ctx->r, ctx->r, n3)) <= tol_abs) break;

        hv_quarry_matvec_3d(ctx, ctx->p_vec, ctx->q_vec);
        double pq = hv_quarry_dot(ctx->p_vec, ctx->q_vec, n3);
        if (fabs(pq) <= 1e-30) break;

        double alpha = rz_old / pq;
        for (int32_t i = 0; i < n3; ++i) {
            ctx->x_sol[i] += alpha * ctx->p_vec[i];
            ctx->r[i]     -= alpha * ctx->q_vec[i];
        }

        if (sqrt(hv_quarry_dot(ctx->r, ctx->r, n3)) <= tol_abs) break;

        hv_quarry_apply_block_jacobi(ctx, ctx->r, ctx->z_prec);
        double rz_new = hv_quarry_dot(ctx->r, ctx->z_prec, n3);
        if (fabs(rz_old) <= 1e-30) break;

        double beta = rz_new / rz_old;
        for (int32_t i = 0; i < n3; ++i) {
            ctx->p_vec[i] = ctx->z_prec[i] + beta * ctx->p_vec[i];
        }
        rz_old = rz_new;
    }

    hv_quarry_clamp_nonneg_3d(ctx->x_sol, n3);
}

static void hv_quarry_solve_bicgstab(HvQuarryCtx* ctx) {
    if (!hv_quarry_ensure_krylov_buffers(ctx)) return;
    const int32_t n3 = ctx->A_mat.count;

    hv_quarry_matvec_3d(ctx, ctx->x_sol, ctx->q_vec);
    for (int32_t i = 0; i < n3; ++i) {
        ctx->r[i] = ctx->rhs[i] - ctx->q_vec[i];
        ctx->r0[i] = ctx->r[i];
        ctx->p_vec[i] = 0.0;
        ctx->v_vec[i] = 0.0;
    }

    const double rhs_norm = sqrt(hv_quarry_dot(ctx->rhs, ctx->rhs, n3));
    const double tol_abs = (double)ctx->p.tol * fmax(1.0, rhs_norm);

    double rho = 1.0, alpha = 1.0, omega = 1.0;

    for (int32_t iter = 0; iter < ctx->p.linear_iters; ++iter) {
        if (sqrt(hv_quarry_dot(ctx->r, ctx->r, n3)) <= tol_abs) break;

        double rho_new = hv_quarry_dot(ctx->r0, ctx->r, n3);
        if (fabs(rho_new) <= 1e-30) break;

        double beta = (rho_new / rho) * (alpha / omega);
        for (int32_t i = 0; i < n3; ++i) {
            ctx->p_vec[i] = ctx->r[i] + beta * (ctx->p_vec[i] - omega * ctx->v_vec[i]);
        }

        hv_quarry_apply_block_jacobi(ctx, ctx->p_vec, ctx->z_prec);
        hv_quarry_matvec_3d(ctx, ctx->z_prec, ctx->v_vec);

        double r0v = hv_quarry_dot(ctx->r0, ctx->v_vec, n3);
        if (fabs(r0v) <= 1e-30) break;
        alpha = rho_new / r0v;

        for (int32_t i = 0; i < n3; ++i) {
            ctx->s_vec[i] = ctx->r[i] - alpha * ctx->v_vec[i];
        }
        if (sqrt(hv_quarry_dot(ctx->s_vec, ctx->s_vec, n3)) <= tol_abs) {
            for (int32_t i = 0; i < n3; ++i) {
                ctx->x_sol[i] += alpha * ctx->z_prec[i];
            }
            break;
        }

        hv_quarry_apply_block_jacobi(ctx, ctx->s_vec, ctx->q_vec);
        hv_quarry_matvec_3d(ctx, ctx->q_vec, ctx->t_vec);

        double tt = hv_quarry_dot(ctx->t_vec, ctx->t_vec, n3);
        if (fabs(tt) <= 1e-30) break;
        omega = hv_quarry_dot(ctx->t_vec, ctx->s_vec, n3) / tt;

        for (int32_t i = 0; i < n3; ++i) {
            ctx->x_sol[i] += alpha * ctx->z_prec[i] + omega * ctx->q_vec[i];
            ctx->r[i] = ctx->s_vec[i] - omega * ctx->t_vec[i];
        }

        rho = rho_new;
        if (fabs(omega) <= 1e-30) break;
    }

    hv_quarry_clamp_nonneg_3d(ctx->x_sol, n3);
}

static void hv_quarry_solve_3d_hydrology(HvQuarryCtx* ctx, bool allow_pde_parallel) {
    const int32_t h = ctx->p.height;
    const size_t total3d = ctx->pw_3d.element_count;

    memcpy(ctx->pw_prev_3d.data, ctx->pw_3d.data, total3d * sizeof(float));

    if (allow_pde_parallel && ctx->pool != NULL) {
        pool_pde_parallel(ctx->pool, (size_t)h, hv_quarry_assemble_3d_range, ctx);
    } else {
        ParallelRange rng = {
            .start_idx = 0,
            .end_idx = (size_t)h,
            .thread_id = 0,
            .user_data = ctx,
            .pool = NULL
        };
        hv_quarry_assemble_3d_range(&rng);
    }

    switch (ctx->p.active_solver) {
        case QUARRY_SOLVER_SOR_BLOCK_TRIDIAG:
            hv_quarry_solve_sor(ctx, allow_pde_parallel);
            break;
        case QUARRY_SOLVER_CG_BLOCK_JACOBI:
            hv_quarry_solve_cg(ctx);
            break;
        case QUARRY_SOLVER_BICGSTAB:
            hv_quarry_solve_bicgstab(ctx);
            break;
        case QUARRY_SOLVER_NONE:
        default:
            hv_quarry_clamp_nonneg_3d(ctx->x_sol, ctx->A_mat.count);
            break;
    }

    for (size_t i = 0; i < total3d; ++i) {
        ctx->pw_3d.data[i] = (float)fmax(0.0, ctx->x_sol[i]);
    }
}

// =========================================================================
// PHẦN 2D: XẤP XỈ 2D & ĐỊNH LUẬT IVERSON (2012) TUYẾN TÍNH HÓA QUARRYING
// =========================================================================
static void hv_quarry_eval_2d_range(ParallelRange* range) {
    HvQuarryCtx* ctx = (HvQuarryCtx*)range->user_data;
    const HvQuarryParams* p = &ctx->p;
    const HvQuarryBuffers* b = &ctx->bufs;

    const int32_t w = p->width;
    const int32_t y0 = (int32_t)range->start_idx;
    const int32_t y1 = (int32_t)range->end_idx;
    const size_t stride_z = ctx->pw_3d.stride_z;

    const bool mode_3d = (p->active_matrix_mode == QUARRY_MATRIX_3D_MIXED_2D);

    for (int32_t y = y0; y < y1; ++y) {
        const int32_t row = y * w;
        for (int32_t x = 0; x < w; ++x) {
            const int32_t idx = row + x;

            const float u_s = b->u_s_arr ? fmaxf(0.0f, b->u_s_arr[idx]) : 0.0f;
            const float mask = b->mask_arr ? hv_quarry_clamp_f(b->mask_arr[idx], 0.0f, 1.0f) : 1.0f;

            float p_ice = 0.0f;
            if (b->p_ice_arr != NULL) {
                p_ice = fmaxf(0.0f, b->p_ice_arr[idx]);
            } else if (b->h_ice_arr != NULL) {
                p_ice = p->rho_ice * p->gravity * fmaxf(0.0f, b->h_ice_arr[idx]);
            }

            float pw_basal = 0.0f;
            float dpw = 0.0f;

            if (mode_3d) {
                const size_t i0 = (size_t)idx;
                const size_t i1 = i0 + stride_z;
                const size_t i2 = i1 + stride_z;

                const float pw_l0 = ctx->pw_3d.data[i0];
                const float pw_l1 = ctx->pw_3d.data[i1];
                const float pw_l2 = ctx->pw_3d.data[i2];
                const float pw_l1_prev = ctx->pw_prev_3d.data[i1];

                pw_basal = (b->p_water_arr != NULL) ? fmaxf(0.0f, b->p_water_arr[idx]) : pw_l1;

                if (b->dpw_in_arr != NULL) {
                    dpw = fmaxf(0.0f, b->dpw_in_arr[idx]);
                } else {
                    const float temporal_fluct = fm_abs(pw_l1 - pw_l1_prev);
                    const float vertical_fluct = fm_abs(pw_l1 - 0.5f * (pw_l0 + pw_l2));
                    dpw = temporal_fluct + vertical_fluct;
                }
            } else {
                pw_basal = (b->p_water_arr != NULL) ? fmaxf(0.0f, b->p_water_arr[idx]) : 0.0f;
                if (b->dpw_in_arr != NULL) {
                    dpw = fmaxf(0.0f, b->dpw_in_arr[idx]);
                } else {
                    const float h_cav = (b->h_cav_arr != NULL) ? fmaxf(0.0f, b->h_cav_arr[idx]) : p->h_cav_default;
                    if (h_cav > p->h_cav_min && u_s > 0.0f) {
                        dpw = p->alpha_roughness * (u_s / h_cav) * (p->rho_water * p->gravity * h_cav);
                    } else {
                        dpw = 0.0f;
                    }
                }
            }

            const float p_eff = fmaxf(p->p_eff_floor, p_ice - pw_basal);
            const float ratio = dpw / p_eff;
            const float ratio_gamma = hv_quarry_pow_gamma(ratio, p->gamma);

            const float g_k = p->k_q * u_s * ratio_gamma * mask;
            const float e_out = p->accumulate_dt ? (g_k * p->dt) : g_k;

            ctx->mat_dpw.data[idx]      = dpw;
            ctx->mat_peff.data[idx]     = p_eff;
            ctx->mat_g_factor.data[idx] = g_k;
            ctx->mat_eq.data[idx]       = e_out;

            if (b->dpw_out)      b->dpw_out[idx] = dpw;
            if (b->p_eff_out)    b->p_eff_out[idx] = p_eff;
            if (b->g_factor_out) b->g_factor_out[idx] = g_k;
            b->e_q_out[idx] = e_out;
        }
    }
}

static int32_t hv_quarry_execute_internal(HvQuarryCtx* ctx, bool allow_pde_parallel) {
    if (!ctx || !ctx->bufs.e_q_out) return -1;
    if (ctx->p.width <= 0 || ctx->p.height <= 0) return -2;

    const int32_t h = ctx->p.height;

    for (int32_t k = 0; k < ctx->p.picard_iters; ++k) {
        if (ctx->p.active_matrix_mode == QUARRY_MATRIX_3D_MIXED_2D) {
            hv_quarry_solve_3d_hydrology(ctx, allow_pde_parallel);
        }

        if (allow_pde_parallel && ctx->pool != NULL) {
            pool_pde_parallel(ctx->pool, (size_t)h, hv_quarry_eval_2d_range, ctx);
        } else {
            ParallelRange rng = {
                .start_idx = 0,
                .end_idx = (size_t)h,
                .thread_id = 0,
                .user_data = ctx,
                .pool = NULL
            };
            hv_quarry_eval_2d_range(&rng);
        }
    }

    return 0;
}

// =========================================================================
// CHẠY ĐỒNG BỘ & BẤT ĐỒNG BỘ (THREADPOOL)
// =========================================================================
int32_t hv_quarry_run_sync(HvQuarryCtx* ctx) {
    if (!ctx) return -1;
    ST(&ctx->last_status, 1, memory_order_release);
    int32_t rc = hv_quarry_execute_internal(ctx, true);
    ST(&ctx->last_status, (rc == 0) ? 2 : rc, memory_order_release);
    return rc;
}

int32_t hv_ffi_quarry_run_sync(HvQuarryCtx* ctx) {
    return hv_quarry_run_sync(ctx);
}

static void* hv_quarry_worker_task(TaskHandle* self, void* arg) {
    (void)self;
    HvQuarryCtx* ctx = (HvQuarryCtx*)arg;
    ST(&ctx->last_status, 1, memory_order_release);
    int32_t rc = hv_quarry_execute_internal(ctx, false);
    ST(&ctx->last_status, (rc == 0) ? 2 : rc, memory_order_release);
    return NULL;
}

bool hv_ffi_quarry_submit_async(HvQuarryCtx* ctx) {
    if (!ctx || !ctx->pool || !ctx->bufs.e_q_out) return false;
    TaskHandle* task = pool_create_task_ex(
        ctx->pool,
        hv_quarry_worker_task,
        ctx,
        TASK_PRIO_NORMAL,
        CORE_TYPE_PCORE
    );
    if (!task) return false;
    ST(&ctx->last_status, 1, memory_order_release);
    pool_submit_task(task, &ctx->job_counter, NULL);
    return true;
}

bool hv_ffi_quarry_poll_done(const HvQuarryCtx* ctx) {
    if (!ctx) return true;
    return LD(&ctx->job_counter, memory_order_acquire) <= 0;
}

void hv_ffi_quarry_wait_done(HvQuarryCtx* ctx) {
    if (!ctx) return;
    pool_wait(&ctx->job_counter);
}

void hv_ffi_quarry_destroy(HvQuarryCtx* ctx) {
    if (!ctx) return;
    hv_ffi_quarry_wait_done(ctx);
    hv_quarry_free_buffers(ctx);
    hv_quarry_aligned_free(ctx);
}
