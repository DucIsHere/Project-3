//
// Created by BaoZhuang on 14/11/2026.
//

#include "Fluvial.h"

Fluvial* fluvial_new(const Fluvial*) {
    Fluvial* cfg  = (Fluvial*)malloc(sizeof(Fluvial));
    if (!cfg) return NULL;

    cfg->FLUVIAL_K = 0.00035f;
    cfg->FLUVIAL_M = 0.5f;
    cfg->FLUVIAL_N = 1.0f;
    cfg->MIN_CAPACITY = 0.01f;
    cfg->CARVE_ITERS = 2;
    cfg->SETTLE_ITERS = 1;
    cfg->BORDER_MARGIN = 1;
    cfg->EPS = 1e-4f;
}

float local_max_slope(float* h, int i, int z, int x, int size) {
    if (!h || size <= 0 || i < 0 || i >= size * size) return 0.0f;
    float hi = h[i];
    float best = 0.0f;
    for (int d = 0; d < 8; d++) {
        int nz = z + DZ[d];
        int nx = x + DX[d];
        if (nz < 0 || nz >= size || nx < 0 || nx >= size) continue;
        float s = (hi - h[nz * size + nx]) / DD[d];
        if (s > best) best = s;
    }
    return best;
}

void stream_power_carve(const Fluvial* cfg, float* h, float* area, const uint8_t* mask, int size, int border) {
    if (!cfg || !h || !area || size <= 2) return;
    int lo = max(1, border + cfg->BORDER_MARGIN);
    int hi = size - lo;
    for (int z = lo; z < hi; z++) {
        int row = z * size;
        for (int x = lo; x < hi; x++) {
            int i = row + x;
            float A = area[i];
            if (A < cfg->MAX_DRAINAGE) continue;
            float S = local_max_slope(h, i, z, x, size);
            if (S <= 0.0f) continue;
            float E = cfg->FLUVIAL_K * (float)nu_pow(A, cfg->FLUVIAL_M) * (float)nu_pow(S, cfg->FLUVIAL_N);
            if (E > cfg->MAX_INCISION) E = cfg->MAX_INCISION;
            if (E <= 0.0f) continue;
            h[i] -= E;
            area[i] = A;
        }
    }
}

bool inBound(int x, int z, int size) {
    return z >= 0 && z < size && x >= 0 && x < size;
}

static inline void pass_flux_downstream(float* flux, int8_t d, int z, int x, int size, float amount) {
    if (d >= 0 && d < 8) {
        int nz = z + DZ[d];
        int nx = x + DX[d];
        if (inBound(nz, nx, size)) {
            flux[nz * size + nx] += amount;
        }
    }
}

void fluvial_transport_sediment(const Fluvial* cfg, float* h, const float* area, const uint8_t* flow_dir, const int32_t* order, int order_len, float* flux, int size, int border) {
    if (!cfg || !h || !area || !flow_dir || !order || !flux || size <= 2 || order_len <= 0) return;
    const int n = size * size;
    memset(flux, 0, (size_t)n * sizeof(float));
    int lo = border + cfg->BORDER_MARGIN;
    if (lo < 1) lo = 1;
    int hi = size - lo;
    if (lo >= hi) return;
    for (int k = 0; k < order_len; k++) {
        int i = order[k];
        if (i < 0 || i >= n) continue;

        int z = i / size;
        int x = i - z * size;
        int outside = (z < lo || z >= hi || x < lo || x >= hi);
        float incoming = flux[i];
        int8_t d = flow_dir[i];
        if (outside) {
            pass_flux_downstream(flux, d, z, x, size, incoming);
            continue;
        }
        float A = area[i];
        if (A < cfg->MAX_DRAINAGE) {
            pass_flux_downstream(flux, d, z, x, size, incoming);
            continue;
        }
        float S = local_max_slope(h, i, z, x, size);
        if (S <= 0.0f) {
            pass_flux_downstream(flux, d, z, x, size, incoming);
            continue;
        }
        float E = 0.5f * cfg->FLUVIAL_K * nu_pow(A, cfg->FLUVIAL_M) * nu_pow(S, cfg->FLUVIAL_N);
        if (E > cfg->MAX_INCISION) E = cfg->MAX_INCISION;
        if (E < 0.0f) E = 0.0f;
        h[i] -= E;
        float qs_local = incoming + E;
        float qs_cap = cfg->TRANSPOT_COEF * nu_pow(A, cfg->FLUVIAL_M) * S;
        if (qs_cap < cfg->MIN_CAPACITY) qs_cap = cfg->MIN_CAPACITY;
        if (qs_local > qs_cap) {
            float deposit = (qs_local - qs_cap) * cfg->DEPOSIT_RATE;
            h[i] += deposit;
            qs_local -= deposit;
        }
        pass_flux_downstream(flux, d, z, x, size, qs_local);
    }
}

void hillslopeDiffusion(Fluvial* cfg, float* h, int32_t size) {
    if (!cfg || !h || size <= 2) {
        return;
    }
    const int n = size * size;
    float* out = (float*)malloc((size_t)n * sizeof(float));
    if (!out) return;
    memcpy(out, h, (size_t)n * sizeof(float));
    const float d = cfg->DIFFUSION_D;
    for (int z = 1; z < size - 1; z++) {
        int row = z * size;
        for (int x = 1; x < size - 1; x++) {
            int i = row + x;
            float lap = h[i - 1] + h[i + 1] + h[i - size] + h[i + size] - 4.0f * h[i];
            out[i] = h[i] + d * lap;
        }
    }
    memcpy(h, out, (size_t)n * sizeof(float));
    free(out);
}