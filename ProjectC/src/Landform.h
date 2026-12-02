#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <math.h>
#include "include\math\NoiseUtil.h"

static int compare_floats(const void* a, const void* b) {
    float fa = *(const float*)a;
    float fb = *(const float*)b;
    return (fa > fb) - (fa < fb);
}

static inline float quantile(float* values, int length, float share) {
    if (length <= 0) { return 0.0f; }
    qsort(values, length, sizeof(float), compare_floats);
    int index = (int)fmaxf(0.0f, fminf((float)(length - 1), roundf(share * (length - 1))));
    return values[index];
}

static inline float smoothstep(float value, float from, float to) {
    float t = fmaxf(0.0F, fminf(1.0F, (value - from) / (to - from)));
    return t * t * (3.0F - 2.0F * t);
}

static inline float lf_random(int seed, int gridX, int gridZ, int purpose) {
    return (valCoord2D(seed + purpose * 1013, gridX, gridZ) + 1.0f) * 0.5f;
}