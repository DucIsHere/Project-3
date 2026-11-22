//
// Created by BaoZhuang on 16/11/2026.
//

#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <stdalign.h>
#include <stdbool.h>
#include <stddef.h>

#include "../concurrent/pool/ThreadPool.h"
#include "../include/math/Interpolation.h"
#include "../include/math/NoiseUtil.h"
#include "../Cell.h"
#include "../Landform.h"

#define GRID 256.0f
#define SEARCH 56.0f
#define STEP 8.0f
#define MIN_RISE 18.0f
#define APEX_RISE 3.0f
#define APEX_HEIGHT 6.0f
#define CORE_COS 0.8f
#define EDGE_COS 0.45f
#define WET_SHARE 0.25f

typedef struct AlluvialFans AlluvialFans;
typedef struct Fan Fan;
typedef struct Cells Cells;
typedef struct FanStruct FanStruct;

struct AlluvialFans {
    float MIN_RADIUS;
    float MAX_RADIUS;
};

struct Fan {
    float x;
    float z;
    float dirX;
    float dirZ;
    float radius;
    float apex;
    float toe;
};

struct Cells {
    float x;
    float z;
    float groundHeight;
    float riverDistance;
    int32_t skip;
    float outDeposit;
    float outIsAlluvialFan;
};

struct FanStruct {
    int32_t seed;
    float density;
    float size;
    float levelsUnit;
    float worldHeight;
    Cells* cells;
    Fan* cachedFans;
    size_t fanCount;
};

void process_alluvial_fans_batch(Thrd* pool, FanStruct* struct_ctx, size_t cell_count);