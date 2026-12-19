// HomeBot Watch OS modular screens: Dynamic Tile Carousel (SWIPE LEFT from home) and the radial
// Pixel-Block Equalizer on Media. (Pixel Pet is retired: swipe down is the Home controls stack.)
#pragma once
#include <lvgl.h>
#include "tile_types.h"


void watch_tiles_build(lv_obj_t *parent);
void watch_tiles_set_meta(int count);
void watch_tiles_upsert(const TileData &tile);
void watch_tiles_render();
void watch_tiles_set_room(float temp_c, float hum_pct, int pm25, void (*scene_cb)(int quad));
bool watch_tiles_next();  // returns true if advanced to next tile
bool watch_tiles_prev();  // returns true if moved back; false if already at tile 0 (return Home)
void watch_tiles_goto(int idx);
void watch_tiles_tick();
int watch_tiles_current();  // index of the tile on display (simulator / tests)
int watch_tiles_count();    // tiles incl. the + ADD TILE store card

void watch_eq_build(lv_obj_t *parent);
void watch_eq_tick(bool playing);
void watch_eq_set_colors(uint32_t a, uint32_t b);  // album-art theme; 0, 0 = built-in palette
