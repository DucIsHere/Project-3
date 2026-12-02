//
// Created by BaoZhuang in 25/11/2026
//

#pragma once

#include "../concurrent/pool/ThreadPool.h"
#include "../include/math/NoiseUtil.h"
#include "../include/math/Interpolation.h"

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) || defined(_WIN64)
#define GLACIAL_API __declspec(dllexport)
#else
#define GLACIAL_API __attribute__((visibility("default")))
#endif

typedef struct GlacialLT GlacialLT;

// D8 directions (N, S, W, E, NW, NE, SW, SE)
static constexpr int32_t GLACIAL_DX[8] = {  0,  0, -1,  1, -1,  1, -1,  1 };
static constexpr int32_t GLACIAL_DZ[8] = { -1,  1,  0,  0, -1, -1,  1,  1 };
static constexpr float   GLACIAL_DD[8] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f };

struct GlacialLT {
    // Vật lý cơ bản
    float RHO_ICE;
    float GRAVITY;

    // ① Linear sliding law: Us = Cs · τb,  τb = ρ_ice · g · H · S
    float SLIDING_CS;
    float ICE_H_COEF;
    float MAX_ICE_THICK;

    // ② Linear glacial erosion: E = KG · Us
    float EROSION_KG;

    // ③ Ice discharge: Qice = kq · Aice
    float DISCHARGE_KQ;

    // ④ Linearized stream power: E = Kg · A^m · S^n
    float STREAM_KG;
    float STREAM_M;
    float STREAM_N;

    // ⑤ Transport capacity: qs_cap = Kt · A^m · S
    float TRANSPORT_KT;
    float MIN_CAPACITY;

    // ⑦ Linear deposition: D = kd · (qs − qs_cap)
    float DEPOSIT_KD;

    // ⑧ Lateral erosion: E_lat = klat · E
    float LATERAL_KLAT;

    // ⑨ Valley floor diffusion: ∂z/∂t = Dv · ∇²z
    float VALLEY_DV;

    // ⑩ Overdeepening: E_od = kod · A^0.5 · |∇²z|
    float OVERDEEP_KOD;
    float MAX_OVERDEEPEN;

    // Điều khiển
    int32_t CARVE_ITERS;
    int32_t SETTLE_ITERS;
    float MAX_INCISION;
    float MIN_DRAINAGE;
    int32_t BORDER_MARGIN;
    float MASK_FALLOFF;
    float EPS;

    int32_t seed;
    int32_t mapSize;
    float ela;
};

GLACIAL_API void glacial_lt_init_defaults(GlacialLT* cfg, int32_t seed, int32_t map_size, float ela);

GLACIAL_API void glacial_lt_apply(
    const GlacialLT* cfg,
    float* heights,
    const uint8_t* erosion_mask,
    float* out_delta,
    int32_t size,
    int32_t border,
    int32_t iterations
);

GLACIAL_API void glacial_lt_compute_mask(const GlacialLT* cfg, const float* h, int32_t n, float* mask);
GLACIAL_API void glacial_lt_compute_flow_dir(const float* h, int32_t size, int8_t* dir);
GLACIAL_API void glacial_lt_build_descending_order(const float* h, int32_t n, uint64_t* buf, int32_t* order);
GLACIAL_API void glacial_lt_compute_flow_accumulation(const int8_t* flow_dir, const int32_t* order, int32_t size, float* out);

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
);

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
);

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
);

GLACIAL_API void glacial_lt_valley_smooth(const GlacialLT* cfg, float* h, const float* mask, const uint8_t* prot, int32_t size);
GLACIAL_API void glacial_lt_shutdown_pool(void);
