// Arduino-free declarative Tile Store data types (shared between firmware and simulator).
#pragma once
#include <stdint.h>

#define HB_MAX_TILES 8

enum TileTpl : uint8_t {
  TPL_QUAD_ARCS = 0,
  TPL_SPARKLINE_KV = 1,
  TPL_MATRIX_GRID = 2,
  TPL_BUTTON_RING = 3,
  TPL_METRIC_RING = 4
};

struct TileRow {
  char key[18];
  char val[14];
  uint32_t col;
};

struct TileBtn {
  char label[10];
  char action[16];
  uint32_t col;
};

struct TileData {
  char id[20];
  uint8_t idx;
  uint8_t total;
  TileTpl tpl;
  uint32_t accent;
  int16_t pct;          // 0..100
  char title[28];
  char metric[20];
  char sub[36];
  char spark[17];       // up to 16 digits '1'..'6'
  char grid[51];        // 50 chars '0'..'4' (10x5 heatmap)
  TileRow rows[3];
  uint8_t row_count;
  TileBtn buttons[5];
  uint8_t btn_count;
  char labels[4][10];   // for quad_arcs
  uint32_t colors[4];
  uint8_t active_quad;
};
