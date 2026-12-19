// HomeBot Watch OS modular screens: Pixel Pet (SWIPE DOWN), Dynamic Tile Carousel (SWIPE RIGHT),
// and radial Pixel-Block Equalizer overlay for Media (SWIPE LEFT).
#pragma once
#include <lvgl.h>
#include "tile_types.h"

void watch_pet_build(lv_obj_t *parent);
void watch_pet_tick();

void watch_tiles_build(lv_obj_t *parent);
void watch_tiles_set_meta(int count);
void watch_tiles_upsert(const TileData &tile);
void watch_tiles_render();
void watch_tiles_set_room(float temp_c, float hum_pct, int pm25, void (*scene_cb)(int quad));
bool watch_tiles_next();  // returns true if advanced to next tile
bool watch_tiles_prev();  // returns true if moved back; false if already at tile 0 (return Home)
void watch_tiles_goto(int idx);
void watch_tiles_tick();

void watch_eq_build(lv_obj_t *parent);
void watch_eq_tick(bool playing);
