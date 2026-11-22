//
// Created by BaoZhuang on 16/11/2026.
//

#include "AlluvialFans.h"

// --- Thuật toán deposit() chuyển sang C ---
static float compute_deposit_c(const Fan* fan, float x, float z, float ground) {
    float dx = x - fan->x;
    float dz = z - fan->z;
    float along = dx * fan->dirX + dz * fan->dirZ;
    if (along <= 0.0f) return 0.0f;

    float distSq = dx * dx + dz * dz;
    if (distSq >= fan->radius * fan->radius) return 0.0f;

    float distance = sqrtf(distSq);
    float sides = smoothstep(along / distance, EDGE_COS, CORE_COS);
    float reach = 1.0f - (distance / fan->radius);
    float profile = powf(reach, 1.7f);
    float surface = fan->toe + (fan->apex - fan->toe) * profile * sqrtf(sides);
    float edges = smoothstep(sides, 0.0f, 0.4f)
                * smoothstep(reach, 0.0f, 0.25f)
                * smoothstep(along, 0.0f, 40.0f);

    float diff = surface - ground;
    return (diff > 0.0f ? diff : 0.0f) * edges;
}

static void alluvial_parallel_worker(ParallelRange* range) {
    FanStruct* ctx = (FanStruct*)range->user_data;
    Cells* cells = ctx->cells;

    for (size_t i = range->start_idx; i < range->end_idx; i++) {
        Cells* c = &cells[i];
        c->outDeposit = 0.0f;
        c->outIsAlluvialFan = 0;

        if (c->skip || c->riverDistance < 0.25f) {
            continue;
        }

        float deposit = 0.0f;
        for (size_t f = 0; f < ctx->fanCount; f++) {
            float d = compute_deposit_c(&ctx->cachedFans[f], c->x, c->z, c->groundHeight);
            if (d > deposit) {
                deposit = d;
            }
        }

        if (deposit > 0.0f) {
            deposit *= smoothstep(c->riverDistance, 0.25f, 0.5f);
            c->outDeposit = deposit;
            if (deposit > ctx->levelsUnit) {
                c->outIsAlluvialFan = 1;
            }
        }
    }
}

void process_alluvial_fans_batch(Thrd* pool, FanStruct* batch_ctx, size_t cell_count) {
    if (!pool || !batch_ctx || cell_count == 0) return;
    pool_pde_parallel(pool, cell_count, alluvial_parallel_worker, batch_ctx);
}