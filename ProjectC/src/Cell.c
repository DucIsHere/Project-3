#include "cell.h"
#include <stdlib.h>
#include <string.h>

void cell_reset(Cell* cell) {
    if (cell) {
        memset(cell, 0, sizeof(Cell));
        // Gán các giá trị mặc định theo đúng bản Java gốc
        cell->regionMoisture = 0.5f;
        cell->regionTemperature = 0.5f;
        cell->biomeRegionEdge = 1.0f;
        cell->riverDistance = 1.0f;
        cell->riverBank = CELL_FAR;
        cell->erosionMask = false;
        cell->terrainMask = 1.0f;
    }
}

Cell* cell_create(void) {
    Cell* cell = (Cell*)malloc(sizeof(Cell));
    if (cell != NULL) {
        cell_reset(cell);
    }
    return cell;
}

void cell_destroy(Cell* cell) {
    free(cell);
}

void cell_copy(Cell* dest, const Cell* src) {
    if (dest && src) {
        memcpy(dest, src, sizeof(Cell));
    }
}