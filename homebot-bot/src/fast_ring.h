// Fast renderer for big lv_arc rings (bezel progress rings, the light and volume dials).
//
// LVGL 8 draws an arc as a masked rectangle covering the arc's whole bounding box, so a
// 408 px ring costs ~166K masked pixels per layer even though the ring itself is ~38K px.
// On the ESP32-S3 that was 15-26 ms per full-screen frame per ring, the biggest cost when
// swiping between pages.
//
// fast_ring_attach() keeps the lv_arc (values, touch, knob, events all unchanged) but hides
// its MAIN and INDICATOR arcs and paints them itself, touching only the ring's own pixels,
// with anti-aliased edges. Colours, widths, angles, rotation and rounded caps are read from
// the arc's styles each frame, so existing styling code keeps working.
#pragma once
#include <lvgl.h>

void fast_ring_attach(lv_obj_t *arc);

// The same renderer for custom-drawn objects (collar, dials, Mac rings, scene wheel), from a
// DRAW_MAIN handler. Angles in LVGL degrees (0 = 3 o'clock, clockwise); radius is the outer edge.
void fast_ring_draw(lv_draw_ctx_t *ctx, lv_point_t c, int32_t radius, int32_t width, int32_t start, int32_t end,
                    lv_color_t color, lv_opa_t opa, bool rounded);
// Filled anti-aliased disc (knobs, caps).
void fast_ring_disc(lv_draw_ctx_t *ctx, float cx, float cy, float r, lv_color_t color, lv_opa_t opa);
