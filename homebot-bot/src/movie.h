// Movie mode: when the cinema player starts a film, the board takes over the whole screen.
//
//   bezel ring    progress in Pumpkin orange (drag it to seek; "Jump to 1:12:05" while dragging)
//   centre        Pumpkin (210 px) looking up at the screen; tap to play / pause, long-press to
//                 leave movie mode
//   left / right  -10 s / +30 s
//   top           "MOVIE · LIGHTS DIMMED" (tap to cycle the room lights), volume chip (tap, then
//                 drag the ring)
//   bottom        title, and "1:12:05 left · ends 23:42"
//
// Paused: Pumpkin dozes off.
// Every movie_* call needs the LVGL lock.
#pragma once
#include <lvgl.h>
#include "companion_types.h"

// home: where the cat lives outside movie mode (centred, home_cat_dy px below the middle).
void movie_build(lv_obj_t *scr, lv_obj_t *home, int home_cat_dy);
bool movie_active();
// Called when movie mode opens or closes (ui.cpp re-checks whether the cat should animate).
void movie_set_on_change(void (*fn)());

void movie_on_link(bool connected);
void movie_on_now_playing(const NowPlaying &np);
void movie_on_tick(float pos, const char *state);
