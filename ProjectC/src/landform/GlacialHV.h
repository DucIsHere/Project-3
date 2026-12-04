//
// Created by BaoZhuang on 26/11/2026.
// Fixed & refactored on 30/11/2026.
//

#pragma once

#include <stdalign.h>
#include <stdint.h>
#include <stdlib.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

#include "../concurrent/pool/ThreadPool.h"
#include "../lib/matrix/Matrix.h"
#include "../lib/matrix/MatrixFastMath.h"
#include "../lib/matrix/MatrixRotateY.h"
#include "../lib/matrix/MatrixRotateX.h"
#include "../matrix/MatrixRotateZ.h"
#include "../lib/matrix/MatrixTransform.h"
#include "../lib/matrix/Matrix3D/Matrix.h"
#include "../lib/matrix/Matrix3D/Matrix1DFragment.h"
#include "../lib/matrix/Matrix3D/Matrix2DFragment.h"
#include "../lib/matrix/Matrix3D/MatrixAtomicFragment.h"
#include "../include/math/Interpolation.h"
#include "../include/math/NoiseUtil.h"

#if defined(_WIN32) || defined(_WIN64)
#define GLACIAL __declspec(dllexport)
#else
#define GLACIAL __attribute__((visibility("default")))
#endif

// =========================================================================
// HẰNG SỐ VẬT LÝ & THIẾT LẬP CỐ ĐỊNH (FIXED SETTINGS - DO C QUẢN LÝ)
// =========================================================================
#define HV_CONST_RHO            910.0f          // Khối lượng riêng của băng (\rho = 910 kg/m^3)
#define HV_CONST_G              9.81f           // Gia tốc trọng trường (g = 9.81 m/s^2)
#define HV_CONST_N_GLEN         3.0f            // Số mũ định luật chảy Glen (n = 3)
#define HV_CONST_GAMMA          1.0e-16f        // Hệ số tốc độ biến dạng Glen \Gamma
#define HV_CONST_M_EXP          1.0f            // Số mũ Weertman sliding m
#define HV_CONST_L_EXP          1.0f            // Số mũ xói mòn Hallet/Herman l
#define HV_CONST_LAMBDA         0.4f            // Độ rỗng trầm tích Exner \lambda
#define HV_CONST_GRAD_EPS       1.0e-6f         // Ngưỡng gradient tối thiểu tránh chia 0
#define HV_CONST_DEG_EPS        1.0e-7f         // Ngưỡng kiểm tra suy biến tensor 2x2
#define HV_CONST_MIN_DELTA      1.0e-4f         // Độ bán rộng tối thiểu cho ELA sigmoid
#define HV_CONST_CACHE_LINE     64              // Alignment đường nhớ cache L1/L2

typedef struct GlacialSIAEquations GlacialSIAEquations;
typedef struct HvErosionPwlOptions HvErosionPwlOptions;
typedef struct HvErosionPwlTable HvErosionPwlTable;
typedef struct HvExnerSorOptions HvExnerSorOptions;
typedef struct HvExnerSorSystem HvExnerSorSystem;
typedef struct HvElaMaskOptions HvElaMaskOptions;
typedef struct HvElaMaskSystem HvElaMaskSystem;
typedef struct HvLateralOdOptions HvLateralOdOptions;
typedef struct HvLateralOdSystem HvLateralOdSystem;
typedef struct HvSiaPoolCtx HvSiaPoolCtx;
typedef struct HvGlacialFFIContext HvGlacialFFIContext;

typedef enum HvFFIOpCode {
    HV_FFI_OP_NONE = 0,
    HV_FFI_OP_GLACIAL_STEP = 1,
    HV_FFI_OP_COPY_OUT = 2
} HvFFIOpCode;

// =========================================================================
// CẤU TRÚC PHƯƠNG TRÌNH SIA BĂNG HÀ (GLACIAL SIA EQUATIONS)
// Layout bộ nhớ khớp 100% với GLACIAL_SIA_LAYOUT bên Java Panama FFM
// =========================================================================
struct GlacialSIAEquations {
    // Kích thước lưới Omega (N x N)
    int32_t width;
    int32_t height;
    int32_t picard_iters;
    float dt;

    // Tham số tùy chỉnh & vật lý
    float gamma;     // \Gamma (nếu <= 0, C tự dùng HV_CONST_GAMMA)
    float n_glen;    // n Glen (nếu <= 0, C tự dùng HV_CONST_N_GLEN)
    float a_dot;     // \dot{a} (tích tụ băng)
    float m_dot;     // \dot{m} (tan băng)

    float c_s;       // C_s (Weertman sliding)
    float m_exp;     // m (nếu <= 0, C tự dùng HV_CONST_M_EXP)
    float rho;       // \rho (nếu <= 0, C tự dùng HV_CONST_RHO)
    float g;         // g (nếu <= 0, C tự dùng HV_CONST_G)
    float k_g;       // K_G (xói mòn phi tuyến)
    float l_exp;     // l (nếu <= 0, C tự dùng HV_CONST_L_EXP)

    float lambda;    // \lambda (nếu <= 0, C tự dùng HV_CONST_LAMBDA)
    float k_t;       // K_t (vận chuyển trầm tích)

    // --- CON TRỎ BỘ NHỚ TRÊN MIỀN Omega ---
    // [Java quản lý & trao đổi In/Out]:
    float* z;          // Cao độ đáy (In/Out)
    float* h_curr;     // Độ dày băng bước k (In/Out)
    float* h_next;     // Scratch: C tự cấp phát nếu Java truyền NULL
    float* slope_s;    // Độ dốc S = |\nabla(z + H)| (Out)
    float* mask_m;     // Mask băng m(.) [0, 1] (Tùy chọn In/Out)
    float* d_curr;     // Scratch: C tự cấp phát nếu Java truyền NULL
    float* d_next;     // Scratch: C tự cấp phát nếu Java truyền NULL
    float* u_sliding;  // Scratch: C tự cấp phát nếu Java truyền NULL
    float* erosion_e;  // Tốc độ xói mòn E (Out)
    float* flux_q;     // Dòng trầm tích q (Out)
    float* area_a;     // Diện tích lưu vực A (Tùy chọn In)
    float* lap_rhs_z;  // Scratch: C tự cấp phát nếu Java truyền NULL
};

// =========================================================================
// PWL (PIECEWISE LINEAR) EROSION TABLE & OPTIONS
// =========================================================================
struct HvErosionPwlOptions {
    float u_min;
    bool enabled;
    bool use_matrix_mode;
    bool clamp_above_u_max;
    bool zero_on_non_positive_u;
};

struct HvErosionPwlTable {
    int32_t num_segments;           // Số đoạn PWL (P >= 1)
    float u_min;
    float u_max;
    float inv_step;                 // P / (u_max - u_min)
    float* m_lut;                   // Bảng hệ số góc độ dài num_segments
    float* b_lut;                   // Bảng hệ số chặn độ dài num_segments
    FloatMatrix mat_m_diag;
    FloatMatrix mat_b_vec;
    HvErosionPwlOptions opts;       // Tùy chọn
    bool c_allocated_buffers;       // C tự quản lý giải phóng bộ đệm nếu true
};

// =========================================================================
// EXNER SOR SYSTEM & OPTIONS
// =========================================================================
struct HvExnerSorOptions {
    bool enabled;           // Bật Exner SOR
    bool use_matrix_mode;   // false -> Simple ON, true -> Matrix ON
    uint8_t _pad0[2];       // Padding căn chỉnh 4 bytes
    int32_t sor_iters;      // Số vòng lặp SOR mỗi bước
    float omega_sor;        // Hệ số relaxation \omega
    float flow_yaw_rad;     // Góc xoay hướng dòng trên mặt phẳng XZ
    float grad_eps;         // Ngưỡng gradient
    float deg_eps;          // Ngưỡng kiểm tra suy biến ma trận 2x2
};

struct HvExnerSorSystem {
    int32_t width;
    int32_t height;
    float dx;
    float dt;
    float lambda;
    float k_t;

    FloatMatrix mat_c_east;
    FloatMatrix mat_c_west;
    FloatMatrix mat_c_north;
    FloatMatrix mat_c_south;
    FloatMatrix mat_rhs;

    HvExnerSorOptions opts;
    bool c_allocated_buffers;
    uint8_t _pad1[7];
};

// =========================================================================
// ELA MASK SYSTEM & OPTIONS
// =========================================================================
struct HvElaMaskOptions {
    bool enabled;           // Bật tính mask ELA
    bool use_matrix_mode;   // false -> Simple ON, true -> Matrix ON
    bool clamp_output_01;   // Kẹp giá trị trong [0.0f, 1.0f]
    uint8_t _pad0;          // Padding căn chỉnh 4 bytes
    float z_ela;            // Cao độ đường cân bằng băng z_ELA
    float delta;            // Độ bán rộng vùng chuyển tiếp \Delta
    float min_delta;        // Ngưỡng \Delta tối thiểu tránh chia 0
    float mask_scale;       // Hệ số nhân bổ sung cho mask
    float phase_yaw_rad;    // Góc xoay pha hướng dòng
};

struct HvElaMaskSystem {
    int32_t width;
    int32_t height;
    FloatMatrix mat_mask;
    HvElaMaskOptions opts;
    bool c_allocated_buffers;
    uint8_t _pad1[7];
};

// =========================================================================
// LATERAL EROSION & OVERDEEPENING SYSTEM & OPTIONS
// =========================================================================
struct HvLateralOdOptions {
    bool enabled;               // Bật Lateral + Overdeepening
    bool apply_ice_mask;        // Áp dụng mask băng mask_m
    bool scale_by_dt;           // Nhân thêm dt khi cập nhật z
    uint8_t _pad0;              // Padding căn chỉnh 4 bytes
    float k_lat;                // Hệ số xói mòn ngang
    float k_od;                 // Hệ số đào sâu (overdeepening)
    float max_dz_per_step;      // Giới hạn dz tối đa mỗi bước
    float min_bed_z;            // Sàn cao độ nền tối thiểu
};

struct HvLateralOdSystem {
    int32_t width;
    int32_t height;
    float dx;
    float dt;

    float* e_lat_out;           // Buffer đầu ra E_lat (tùy chọn, có thể NULL)
    float* e_od_out;            // Buffer đầu ra E_od (tùy chọn, có thể NULL)
    float* laplacian_z_out;     // Buffer đầu ra Laplacian z (tùy chọn, có thể NULL)

    HvLateralOdOptions opts;
    bool c_allocated_buffers;
    uint8_t _pad1[3];
};

// =========================================================================
// SIA POOL CONTEXT (Khớp layout 100% với HV_POOL_CTX bên Java)
// =========================================================================
struct HvSiaPoolCtx {
    GlacialSIAEquations* eq;
    const HvErosionPwlTable* erosion_pwl;
    HvExnerSorSystem* exner_sor;
    HvElaMaskSystem* ela_mask;
    HvLateralOdSystem* lateral_od;

    float dx;
    float omega_sor;
    int32_t sor_iters;
    float d_blend;
    float d_max;
    float s_max;
    float p_eff_floor;
    uint32_t _pad0;
};

// =========================================================================
// FFI CONTEXT (Dành cho Panama FFM & DAG Pipeline)
// =========================================================================
struct HvGlacialFFIContext {
    Thrd* pool;
    FFMContext* ffi_ctx;
    GlacialSIAEquations* eq;
    HvSiaPoolCtx* args;
    uint32_t op_code;
    int32_t status;         // 0 = OK, < 0 = lỗi
    size_t copy_bytes;      // Số byte dùng khi copy in/out qua buffer FFM

    // Cờ ghi nhận buffer do C tự cấp phát (Java truyền NULL) để C tự dọn dẹp
    bool c_allocated_h_next;
    bool c_allocated_d_curr;
    bool c_allocated_d_next;
    bool c_allocated_u_sliding;
    bool c_allocated_lap_rhs_z;
    bool c_allocated_slope_s;
    bool c_allocated_erosion_e;
    bool c_allocated_flux_q;
};

// =========================================================================
// FUNCTION DECLARATIONS (FFI & Core Solvers)
// =========================================================================
void hv_run_glacial_step(Thrd* pool, HvSiaPoolCtx* args);
HvGlacialFFIContext* hv_ffi_create_context(Thrd* pool, void* java_in_buffer, void* java_out_buffer, size_t data_size, GlacialSIAEquations* eq, HvSiaPoolCtx* args);
void hv_ffi_destroy_context(HvGlacialFFIContext* ctx);
int32_t hv_ffi_exec(HvGlacialFFIContext* ctx, uint32_t op_code);
bool hv_ffi_submit_dag(HvGlacialFFIContext* ctx, pc_counter_t* counter);

// PWL Functions
void hv_pwl_default_options(HvErosionPwlOptions* opts);
void hv_pwl_build_uniform(HvErosionPwlTable* tbl, float k_g, float l_exp, float u_max, float* m_lut_buf, float* b_lut_buf, int32_t num_segments, int32_t grid_w, int32_t grid_h, float* m_diag_buf, float* b_vec_buf, const HvErosionPwlOptions* opts);
void hv_ffi_build_erosion_pwl(HvErosionPwlTable* tbl, float k_g, float l_exp, float u_min, float u_max, float* m_lut_buf, float* b_lut_buf, int32_t num_segments, int32_t grid_w, int32_t grid_h, float* m_diag_buf, float* b_vec_buf, bool enabled, bool use_matrix_mode, bool clamp_above_u_max, bool zero_on_non_positive_u);
void hv_pwl_destroy(HvErosionPwlTable* tbl);

// Exner SOR Functions
void hv_exner_sor_default_options(HvExnerSorOptions* opts);
void hv_exner_sor_solve(HvExnerSorSystem* sys, const float* z_k, const float* erosion_e, const float* area_a, float* z_out);
void hv_ffi_init_exner_sor(HvExnerSorSystem* sys, int32_t width, int32_t height, float dx, float dt, float lambda, float k_t, float* c_east_buf, float* c_west_buf, float* c_north_buf, float* c_south_buf, float* rhs_buf, bool enabled, bool use_matrix_mode, int32_t sor_iters, float omega_sor, float flow_yaw_rad, float grad_eps, float deg_eps, const float* z_k, const float* erosion_e, const float* area_a, float* z_out);
void hv_exner_sor_destroy(HvExnerSorSystem* sys);

// ELA Mask Functions
void hv_ela_mask_default_options(HvElaMaskOptions* opts);
void hv_ela_mask_compute(HvElaMaskSystem* sys, const float* z_k, float* mask_out);
void hv_ffi_init_ela_mask(HvElaMaskSystem* sys, int32_t width, int32_t height, float* mat_mask_buf, bool enabled, bool use_matrix_mode, bool clamp_output_01, float z_ela, float delta, float min_delta, float mask_scale, float phase_yaw_rad, const float* z_k, float* mask_out);
void hv_ela_mask_destroy(HvElaMaskSystem* sys);

// Lateral Overdeepening Functions
void hv_lateral_od_default_options(HvLateralOdOptions* opts);
void hv_ffi_init_lateral_od(HvLateralOdSystem* sys, int32_t width, int32_t height, float dx, float dt, float* e_lat_out, float* e_od_out, float* laplacian_z_out, bool enabled, bool apply_ice_mask, bool scale_by_dt, float k_lat, float k_od, float max_dz_per_step, float min_bed_z);
void hv_lateral_od_step_range(const HvLateralOdSystem* sys, const float* z_in, const float* erosion_e, const float* area_a, const float* mask_m, float* z_out, int32_t y_start, int32_t y_end);
void hv_lateral_od_solve(const HvLateralOdSystem* sys, const float* z_in, const float* erosion_e, const float* area_a, const float* mask_m, float* z_out);
void hv_lateral_od_destroy(HvLateralOdSystem* sys);

// =========================================================================
// ICE FLOW KRYLOV / SOR SOLVER SYSTEM
// =========================================================================
typedef struct HvIceFlowParams HvIceFlowParams;
typedef struct HvIceSolverFlags HvIceSolverFlags;
typedef struct HvIceFlowGrid HvIceFlowGrid;
typedef struct HvStencil5 HvStencil5;
typedef struct HvIceFlowCtx HvIceFlowCtx;
typedef enum HvIceSolverKind HvIceSolverKind;

enum HvIceSolverKind {
    ICE_SOLVER_SOR      = 0,
    ICE_SOLVER_CG       = 1,
    ICE_SOLVER_BICGSTAB = 2
};

struct HvIceSolverFlags {
    bool use_sor;
    bool use_cg;
    bool use_bicgstab;
    uint8_t _pad0;
};

struct HvIceFlowParams {
    int32_t width;
    int32_t height;
    int32_t picard_iters;
    int32_t linear_iters;
    float dx;
    float dy;
    float dt;
    float gamma;
    float omega_sor;
    float tol;
    float a_dot_default;
    float m_dot_default;
    float min_h;
    float max_h;
    float grad_s_cap;
    HvIceSolverFlags solver_flags;
    HvIceSolverKind active_solver;
};

struct HvIceFlowGrid {
    FloatMatrix h;          // Độ dày băng H
    FloatMatrix z;          // Cao độ nền z
    FloatMatrix s;          // Mặt băng S = z + H
    FloatMatrix accum;      // Mảng tích tụ \dot{a}
    FloatMatrix melt;       // Mảng tan \dot{m}
    FloatMatrix grad_x;     // Đầu ra \partial S / \partial x
    FloatMatrix grad_y;     // Đầu ra \partial S / \partial y
};

struct HvStencil5 {
    int32_t count;
    double* c;
    double* w;
    double* e;
    double* s;
    double* n;
};

struct HvIceFlowCtx {
    HvIceFlowParams p;
    Thrd* pool;
    FFMContext* ffi_ctx;
    pc_counter_t job_counter;
    _Atomic(int32_t) last_status;

    HvIceFlowGrid grid;

    double* h_curr_d;
    double* h_work_d;
    double* z_d;
    double* d_k;
    double* rhs;

    HvStencil5 A_mat;

    double* r;
    double* r0;
    double* u;
    double* v;
    double* q;
    double* t;
};

HvIceSolverKind hv_ice_flow_normalize_flags(HvIceSolverFlags* flags);
HvIceSolverKind hv_ice_flow_set_solver(HvIceSolverFlags* flags, HvIceSolverKind kind);
void hv_ice_flow_default_params(HvIceFlowParams* params, int32_t width, int32_t height);
HvIceFlowCtx* hv_ffi_iceflow_create(Thrd* pool, int32_t width, int32_t height, int32_t picard_iters, int32_t linear_iters, float dx, float dy, float dt, float gamma, float omega_sor, float tol, float a_dot_default, float m_dot_default, float min_h, float max_h, float grad_s_cap, bool use_sor, bool use_cg, bool use_bicgstab, void* java_in_buf, void* java_out_buf, size_t ffi_byte_size);
void hv_ffi_iceflow_set_solver_flags(HvIceFlowCtx* ctx, bool use_sor, bool use_cg, bool use_bicgstab);
void hv_ffi_iceflow_load_grid(HvIceFlowCtx* ctx, const float* z_in, const float* h_in, const float* accum_in, const float* melt_in);
int32_t hv_ice_flow_run_sync(HvIceFlowCtx* ctx);
bool hv_ffi_iceflow_submit_async(HvIceFlowCtx* ctx);
bool hv_ffi_iceflow_poll_done(const HvIceFlowCtx* ctx);
void hv_ffi_iceflow_wait_done(HvIceFlowCtx* ctx);
void hv_ffi_iceflow_read_outputs(const HvIceFlowCtx* ctx, float* h_out, float* s_out, float* grad_x_out, float* grad_y_out);
void hv_ffi_iceflow_extract_subgrid(const HvIceFlowCtx* ctx, int32_t field_selector, float* dest_data, int32_t dest_width, int32_t dest_height, int32_t dest_x, int32_t dest_y, int32_t src_x, int32_t src_y, int32_t width, int32_t height);
void hv_ffi_iceflow_destroy(HvIceFlowCtx* ctx);


typedef struct HvAbrasionParams HvAbrasionParams;
typedef struct HvAbrasionBuffers HvAbrasionBuffers;
typedef struct HvAbrasionCtx HvAbrasionCtx;

struct HvAbrasionParams {
    int32_t width;
    int32_t height;
    int32_t picard_iters;
    float dx;
    float dy;
    float dt;
    float k_abr;            // K_abr
    float c_default;        // Nồng độ debris mặc định [0..1] nếu c_arr == NULL
    float rho_ice;          // \rho_i
    float gravity;          // g
    float p_water_default;  // p_w mặc định nếu p_water_arr == NULL
    float sigma_crit;       // \sigma_crit (vd. 1e6..1e7 Pa hoặc đơn vị đồng nhất với \sigma_n)
    float sliding_coeff;    // Hệ số trượt dự phòng nếu u_s_arr == NULL
    float sliding_exp_m;    // Số mũ trượt m (mặc định 2.5f)
    bool accumulate_dt;     // true: xuất \Delta E = \dot{E} * dt; false: xuất tốc độ \dot{E}_abr
};

struct HvAbrasionBuffers {
    const float* u_s_arr;       // Vận tốc trượt U_s từ bước ① (có thể NULL -> tính dự phòng)
    const float* c_arr;         // Nồng độ debris c [0..1] (có thể NULL -> dùng c_default)
    const float* h_ice_arr;     // Độ dày băng H (cần cho \sigma_n = \rho_i g H - p_w hoặc tính \nabla S)
    const float* z_bed_arr;     // Cao độ nền z (tùy chọn cho gradient mặt băng S = z + H)
    const float* p_water_arr;   // Áp lực nước đáy p_w (có thể NULL -> dùng p_water_default)
    const float* sigma_crit_arr;// \sigma_crit theo ô (có thể NULL -> dùng sigma_crit)

    float* f_factor_out;        // f_i^(k) = K_abr * c_i * (1 - \sigma_n / \sigma_crit)^+ (tùy chọn)
    float* e_abr_out;           // Đầu ra chính: E_abr (Mat 2D phẳng width * height)
};

struct HvAbrasionCtx {
    HvAbrasionParams p;
    Thrd* pool;
    pc_counter_t job_counter;
    _Atomic(int32_t) last_status;
    HvAbrasionBuffers bufs;
};

void hv_abrasion_default_params(HvAbrasionParams* p, int32_t width, int32_t height);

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
);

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
);

int32_t hv_abrasion_run_sync(HvAbrasionCtx* ctx);
bool hv_ffi_abrasion_submit_async(HvAbrasionCtx* ctx);
bool hv_ffi_abrasion_poll_done(const HvAbrasionCtx* ctx);
void hv_ffi_abrasion_wait_done(HvAbrasionCtx* ctx);
void hv_ffi_abrasion_destroy(HvAbrasionCtx* ctx);

#define HV_QUARRY_NUM_LAYERS        3           // L0: Bedrock, L1: Cavity/water film, L2: Ice bottom
#define HV_QUARRY_LAYER_BEDROCK     0
#define HV_QUARRY_LAYER_CAVITY      1
#define HV_QUARRY_LAYER_ICE_BOTTOM  2

#define HV_QUARRY_DEFAULT_RHO_ICE   910.0f      // kg/m^3
#define HV_QUARRY_DEFAULT_RHO_WATER 1000.0f     // kg/m^3
#define HV_QUARRY_DEFAULT_GRAVITY   9.81f       // m/s^2
#define HV_QUARRY_DEFAULT_GAMMA     0.75f       // Iverson (2012): gamma ~ 0.5 - 1.0
#define HV_QUARRY_DEFAULT_PEFF_MIN  1.0e3f      // Pa (ngưỡng P_eff tối thiểu tránh chia 0)
#define HV_QUARRY_DEFAULT_HCAV_MIN  1.0e-5f     // m (ngưỡng h_cav tối thiểu tránh chia 0)
#define HV_QUARRY_DEFAULT_OMEGA_SOR 1.55f       // Hệ số relaxation SOR
#define HV_QUARRY_DEFAULT_TOL       1.0e-5f     // Ngưỡng hội tụ solver tuyến tính

typedef enum HvQuarrySolverKind {
    QUARRY_SOLVER_SOR_BLOCK_TRIDIAG = 0, // SOR block-tridiagonal 3 lớp (mặc định an toàn)
    QUARRY_SOLVER_CG_BLOCK_JACOBI   = 1, // CG với preconditioner block-Jacobi 3x3
    QUARRY_SOLVER_BICGSTAB          = 2, // BiCGSTAB với preconditioner block-Jacobi 3x3
    QUARRY_SOLVER_NONE              = 3  // Không dùng solver tuyến tính (nhánh cục bộ / 2D)
} HvQuarrySolverKind;

typedef struct HvQuarrySolverFlags {
    bool use_sor_block_tridiag;
    bool use_cg_block_jacobi;
    bool use_bicgstab;
    bool use_none;
} HvQuarrySolverFlags;

typedef enum HvQuarryMatrixMode {
    QUARRY_MATRIX_2D_ONLY     = 0,       // Matrix2D thông thường (xấp xỉ 2D)
    QUARRY_MATRIX_3D_MIXED_2D = 1        // Matrix3D (3 lớp L0,L1,L2) pha Matrix2D (đầu ra E_q)
} HvQuarryMatrixMode;

typedef struct HvQuarryMatrixFlags {
    bool use_matrix_2d;
    bool use_matrix_3d_mixed_2d;
    uint8_t _pad0[2];
} HvQuarryMatrixFlags;

typedef enum HvQuarryLayerId {
    QUARRY_LAYER_PW_3D    = 0,
    QUARRY_LAYER_KH_3D    = 1,
    QUARRY_LAYER_MELT_3D  = 2,
    QUARRY_LAYER_DRAIN_3D = 3
} HvQuarryLayerId;

typedef struct HvQuarryParams {
    int32_t width;              // N_x
    int32_t height;             // N_y
    int32_t picard_iters;       // Số vòng lặp Picard ngoài
    int32_t linear_iters;       // Số vòng lặp tối đa của SOR / CG / BiCGSTAB

    float dx;                   // Bước lưới X (m)
    float dy;                   // Bước lưới Y (m)
    float dz;                   // Khoảng cách giữa các lớp Z (m)
    float dt;                   // Bước thời gian \Delta t (s)

    float k_q;                  // Hệ số xói mòn quarrying K_q
    float gamma;                // Số mũ Iverson \gamma \in [0.5, 1.0]
    float rho_ice;              // \rho_ice (kg/m^3)
    float rho_water;            // \rho_w (kg/m^3)
    float gravity;              // g (m/s^2)

    float alpha_roughness;      // Hệ số nhám \alpha cho xấp xỉ 2D
    float h_cav_default;        // Chiều cao cavity mặc định h_cav (m) nếu h_cav_arr == NULL
    float k_h_default;          // Độ dẫn thủy lực K_h mặc định nếu không gán lớp 3D
    float p_eff_floor;          // Sàn P_eff tối thiểu tránh chia 0 (Pa)
    float h_cav_min;            // Ngưỡng h_cav tối thiểu (m)

    float omega_sor;            // Hệ số relaxation SOR \in (0, 2)
    float tol;                  // Sai số hội tụ tương đối / tuyệt đối

    bool accumulate_dt;         // true: xuất \Delta E_q = \dot{E}_q * dt; false: xuất \dot{E}_q
    uint8_t _pad0[3];

    HvQuarrySolverFlags solver_flags;
    HvQuarrySolverKind  active_solver;
    HvQuarryMatrixFlags matrix_flags;
    HvQuarryMatrixMode  active_matrix_mode;
} HvQuarryParams;

typedef struct HvQuarryBuffers {
    // Đầu vào 2D (FloatMatrix / mảng phẳng width * height)
    const float* u_s_arr;       // Vận tốc trượt đáy U_s (m/s) - bắt buộc (hoặc xem như 0 nếu NULL)
    const float* h_ice_arr;     // Độ dày băng H (m) dùng tính p_ice = \rho_ice * g * H nếu p_ice_arr == NULL
    const float* p_ice_arr;     // Áp suất băng p_ice (Pa) (tùy chọn, ưu tiên hơn h_ice_arr)
    const float* p_water_arr;   // Áp lực nước đáy 2D p_w (Pa) (tùy chọn; ở chế độ 3D nếu NULL thì lấy lớp L1)
    const float* h_cav_arr;     // Chiều cao cavity h_cav (m) cho xấp xỉ 2D (tùy chọn -> dùng h_cav_default)
    const float* dpw_in_arr;    // \Delta p_w cung cấp ngoài (tùy chọn; nếu NULL thì tự tính theo chế độ 2D/3D)
    const float* mask_arr;      // Mask băng/hoạt động [0..1] (tùy chọn)

    // Đầu ra 2D (Mat2D)
    float* dpw_out;             // \Delta p_w đã tính (tùy chọn, có thể NULL)
    float* p_eff_out;           // P_eff = p_ice - p_w (tùy chọn, có thể NULL)
    float* g_factor_out;        // g_i^(k) = K_q * U_{s,i} * (\Delta p_{w,i} / P_{eff,i})^\gamma (tùy chọn)
    float* e_q_out;             // Đầu ra chính Mat2D: \dot{E}_q hoặc \Delta E_q (bắt buộc)
} HvQuarryBuffers;

// Stencil 7-điểm cho hệ 3D (3 lớp): I - dt * L_3D(K_h)
typedef struct HvQuarryStencil7 {
    int32_t count;              // 3 * width * height
    double* c;                  // Đường chéo chính
    double* w;                  // x - 1
    double* e;                  // x + 1
    double* s;                  // y - 1
    double* n;                  // y + 1
    double* d;                  // z - 1 (lớp dưới)
    double* u;                  // z + 1 (lớp trên)
} HvQuarryStencil7;

typedef struct HvQuarryCtx {
    HvQuarryParams p;
    Thrd* pool;
    pc_counter_t job_counter;
    _Atomic(int32_t) last_status;   // 0 = idle/init, 1 = running, 2 = done, < 0 = error

    HvQuarryBuffers bufs;

    // Phần Matrix3D (3 lớp: L0=Bedrock, L1=Cavity/WaterFilm, L2=IceBottom)
    FloatMatrix3 pw_3d;             // p_w(x, y, z), dim_z = 3
    FloatMatrix3 pw_prev_3d;        // p_w^(k)(x, y, z)
    FloatMatrix3 kh_3d;             // K_h(x, y, z)
    FloatMatrix3 melt_3d;           // \dot{m}_melt(x, y, z)
    FloatMatrix3 drain_3d;          // \dot{d}_drain(x, y, z)

    // Phần Matrix2D (đầu ra / làm việc mặt phẳng 2D)
    FloatMatrix mat_dpw;
    FloatMatrix mat_peff;
    FloatMatrix mat_g_factor;
    FloatMatrix mat_eq;

    // Bộ đệm double cho bộ giải hệ tuyến tính 3D (3 * N_x * N_y)
    HvQuarryStencil7 A_mat;
    double* x_sol;
    double* rhs;
    double* r;
    double* r0;
    double* z_prec;
    double* p_vec;
    double* q_vec;
    double* v_vec;
    double* s_vec;
    double* t_vec;
} HvQuarryCtx;

GLACIAL HvQuarrySolverKind hv_quarry_normalize_solver_flags(HvQuarrySolverFlags* flags);
GLACIAL HvQuarrySolverKind hv_quarry_set_solver(HvQuarrySolverFlags* flags, HvQuarrySolverKind kind);

GLACIAL HvQuarryMatrixMode hv_quarry_normalize_matrix_flags(HvQuarryMatrixFlags* flags);
GLACIAL HvQuarryMatrixMode hv_quarry_set_matrix_mode(HvQuarryMatrixFlags* flags, HvQuarryMatrixMode mode);

GLACIAL void hv_quarry_default_params(HvQuarryParams* params, int32_t width, int32_t height);

GLACIAL HvQuarryCtx* hv_ffi_quarry_create(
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
);

GLACIAL void hv_ffi_quarry_set_solver_flags(
    HvQuarryCtx* ctx,
    bool use_sor_block_tridiag,
    bool use_cg_block_jacobi,
    bool use_bicgstab,
    bool use_none
);

GLACIAL void hv_ffi_quarry_set_matrix_mode(
    HvQuarryCtx* ctx,
    bool use_matrix_2d,
    bool use_matrix_3d_mixed_2d
);

GLACIAL void hv_ffi_quarry_bind_buffers(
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
);

GLACIAL int32_t hv_ffi_quarry_set_layer_data(
    HvQuarryCtx* ctx,
    int32_t field_id,
    int32_t layer_z,
    const float* layer_data_2d
);

GLACIAL int32_t hv_ffi_quarry_get_layer_data(
    const HvQuarryCtx* ctx,
    int32_t field_id,
    int32_t layer_z,
    float* out_layer_data_2d
);

GLACIAL int32_t hv_quarry_run_sync(HvQuarryCtx* ctx);
GLACIAL int32_t hv_ffi_quarry_run_sync(HvQuarryCtx* ctx);
GLACIAL bool hv_ffi_quarry_submit_async(HvQuarryCtx* ctx);
GLACIAL bool hv_ffi_quarry_poll_done(const HvQuarryCtx* ctx);
GLACIAL void hv_ffi_quarry_wait_done(HvQuarryCtx* ctx);
GLACIAL void hv_ffi_quarry_destroy(HvQuarryCtx* ctx);
