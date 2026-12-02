//
// Created by BaoZhuang on 14/11/2026.
//

#pragma once

#include <stdalign.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdbool.h>
#include <float.h>
#include <string.h>
#include "../include/math/NoiseUtil.h"
#include "../include/math/Interpolation.h"
#include "../concurrent/pool/ThreadPool.h"
#include "../Modifier.h"

#define e 2.718281828459045235360287471

typedef struct Fluvial Fluvial;

// D8 directions (N, S, W, E, NW, NE, SW, SE)
static const int DX[8] = { 0, 0, -1, 1, -1, 1, -1, 1};
static const int DZ[8] = {-1, 1, 0, 0, -1, -1, 1, 1};
static const float DD[8] = {1.0f, 1.0f, 1.0f, 1.0f, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f};

struct Fluvial {
    // Stream Power Law: E = K · A^m · S^n
    float FLUVIAL_K; // Erodbility
    float FLUVIAL_M; // Area exponent
    float FLUVIAL_N; // Slope Exponent (n = 1 so SPL is linear)
    float MAX_INCISION;
    float MAX_DRAINAGE; // thresold A to get a "river"

    // Linearzied Exner: qs = C · A^m · S, deposit = (qs_in − qs_cap) · rate
    float TRANSPOT_COEF; // Transpot capacity coefficient
    float DEPOSIT_RATE; // Deposition rate under overload
    float MIN_CAPACITY; // Capcity floor to avoid division by zero

    // Diffusion: ∂z/∂t = D · ∇²z
    float DIFFUSION_D; // hillslope diffusion coefficient

    // Control the number of iterations
    int32_t CARVE_ITERS; // net incision
    int32_t SETTLE_ITERS; // incision and deposition

    // Prevent seams between tiles
    int32_t BORDER_MARGIN;

    float EPS;

    int32_t seed;
    int32_t mapSize;
    Modifier* modifier;
};

void stream_power_carve(const Fluvial* cfg,float* h, float* area, const uint8_t* mask, int size, int border);
float local_max_slope(float* h, int i, int z, int x, int size);
bool inBound(int x, int z, int size);
void fluvial_transport_sediment(const Fluvial* cfg, float* h, const float* area, const uint8_t* flow_dir, const int32_t* order, int order_len, float* flux, int size, int border);
void hillslopeDiffusion(Fluvial* cfg, float* h, int32_t size);
void fluvial_compute_flow_dir(const float* h, int size, int8_t* dir);
void fluvial_build_descending_order(const float* h, uint64_t* buf, int32_t* order);
void fluvial_compute_flow_accumulation(const int8_t* flow_dir, const int32_t* order, int order_len, int size, float* out);
