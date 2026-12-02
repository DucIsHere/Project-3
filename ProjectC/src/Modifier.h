//
// Created by BaoZhuang on 17/11/2026.
//

#pragma once

#include "Cell.h"
#include "include/math/NoiseUtil.h"
#include <stdbool.h>

typedef struct Modifier Modifier;

struct Modifier {
    float min;
    float max;
    float range;
    bool invert;
};

static inline float values(const Modifier* modi, float value) {
    float result;
    if (value > modi->max) {
        result = 1.0f;
    } else if (value < modi->min) {
        result = 0.0f;
    } else {
        result = (value - modi->min) / modi->range;
    }
    return modi->invert ? (1.0f - result) : result;
}

static inline float modify(const Modifier *modi, const Cell* cell, float value) {
    float strength_modifier = 1.0f;
    float erosion_modifier = cell->erosionModifier;
    if (erosion_modifier != 1.0f) {
        float alpha = map(cell->terrainRegionEdge, 0.0f, 0.15f, 0.15f);
        strength_modifier = lerp(1.0f, erosion_modifier, alpha);
    }

    if (cell->riverDistance < 0.1f) {
        strength_modifier *= map(cell->riverDistance, 0.002f, 0.1f, 0.098f);
    }

    float value_mod = values(modi, cell->height);
    return value_mod * strength_modifier * value;

}
