//
// Created by BaoZhuang on 15/11/2026.
//

#pragma once

#include <stdint.h>
#include "Cell.h"

typedef struct height height;

struct height {
    float height;
    float gradient_x;
    float gradient_y;
};

void at(Cell* nodes, int mapSize, float posX, float posY, height* out_pos);
void reset(height* h);
