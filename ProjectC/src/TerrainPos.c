//
// Created by BaoZhuang on 15/11/2026.
//

#include "TerrainPos.h"

void at(Cell* nodes, int mapSize, float posX, float posY, height* out_pos) {
     int coordX = (int)posX;
     int coordY = (int)posY;

     float x = posX - coordX;
     float y = posY - coordY;

     int nodeIndexNW = coordY * mapSize + coordX;

     float heightNW = nodes[nodeIndexNW].height;
     float heightNE = nodes[nodeIndexNW + 1].height;
     float heightSW = nodes[nodeIndexNW + mapSize].height;
     float heightSE = nodes[nodeIndexNW + mapSize + 1].height;

     if (out_pos->gradient_x) {
          out_pos->gradient_x = (heightNE - heightNW) * (1.0f - y) + (heightSE - heightSW) * y;
     }

     if (out_pos->gradient_y) {
          out_pos->gradient_y = (heightSW - heightNW) * (1.0f - x) + (heightSE - heightNE) * x;
     }

     if (out_pos->height) {
          out_pos->height = heightNW * (1.0f - x) * (1.0f - y) + heightNE * x * (1.0f - y) + heightSW * y + heightSE * x * y;
     }
}

void reset(height* nodes) {
     nodes->gradient_x = 0.0f;
     nodes->gradient_y = 0.0f;
     nodes->height = 0.0f;
}