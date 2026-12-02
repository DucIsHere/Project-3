#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdalign.h>

#define CELL_FAR 100.0f

typedef struct Cell {
    float height;
    float localErosion;
    float localErosion2;
    float sediment;
    float sediment2;
    float gradient;
    float regionMoisture;
    float regionTemperature;
    float continentId;
    float continentNoise;
    float continentEdge;
    float continentalness;
    float terrainRegionId;
    float terrainRegionEdge;
    int64_t terrainRegionCenter;
    float biomeRegionId;
    float biomeRegionEdge;
    float macroBiomeId;
    float biomeVariant;
    float riverDistance;
    float waterLevel;
    float riverBank;
    int32_t coastFeature;
    float riverWidth;
    int32_t continentX;
    int32_t continentZ;
    bool erosionMask;
    float terrainMask;
    float borderMask;
    float mountainChainAlpha;
    float erosion;
    float erosionModifier;
    float weirdness;
    float temperature;
    float moisture;
} Cell;

#ifdef __cplusplus
extern "C" {
#endif

Cell* cell_create(void);
void cell_destroy(Cell* cell);
void cell_copy(Cell* dest, const Cell* src);
void cell_reset(Cell* cell);

#ifdef __cplusplus
}
#endif