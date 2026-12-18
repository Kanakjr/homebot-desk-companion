// The movie-night cat: pre-rendered sprite clips plus live pupils.
//
// The cat is Pumpkin, a chubby orange tabby. The art comes from tools/cat/make_cat.py
// (src/cat_pack.h, generated at build time) in two sizes: a full-screen 466 px pack for the Face
// page and a 280 px pack for movie mode. Frames are palette-indexed and run-length coded. Each frame is decoded once into
// an index buffer in PSRAM, only the rectangle that changed is invalidated, and the LVGL draw
// callback just looks colours up for the band it is rendering. The pupils are drawn on top
// every frame, so the gaze can follow touch and tilt between sprite frames.
//
// face.cpp stays the brain (moods, reactions, blinks, gaze); with HB_CAT=1 it drives this
// module instead of drawing its own eyes. Everything here runs with the LVGL lock held.
#pragma once
#include <lvgl.h>

#ifndef HB_CAT
#define HB_CAT 1
#endif

// Creates the cat on parent, centred (x/y offset from centre). Not clickable: touches go
// through to whatever is underneath (the face object handles them).
lv_obj_t *cat_build(lv_obj_t *parent, int dx, int dy);

// Move the cat to another parent (movie mode borrows it), keeping it centred with the offset.
// small picks the 280 px pack instead of the full-screen one.
void cat_attach(lv_obj_t *parent, int dx, int dy, bool small = false);

// The animation timer only runs while visible.
void cat_set_visible(bool visible);

// Looping clip the cat returns to: "idle" or "sleep".
void cat_set_base(const char *clip);
// One-shot clip ("blink", "ear", "happy"), then back to the base clip. "ear" twitches a
// random ear ("earL" / "earR" pick one).
// A blink never interrupts a bigger one-shot.
void cat_play(const char *clip);

// Movie mode decides the looping clip itself: while forced, cat_set_base() is ignored.
// nullptr hands control back.
void cat_force_base(const char *clip);

lv_obj_t *cat_obj();

// Sprite brightness, 255 = normal (rescales the palette; pupils stay dark).
void cat_set_dim(uint8_t level);

// Gaze, -1..1 on each axis (0, 0 = looking at you).
void cat_set_gaze(float gx, float gy);
