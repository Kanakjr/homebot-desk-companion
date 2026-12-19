// Shared Pixel-Block LED primitives for HomeBot UI v2 (466x466 round AMOLED).
// Matches the 12x10 Stepped Chonk Cat visual language with crisp true-black gaps.
// Zero floating-point heap overhead; pure lv_draw_rect calls (< 1 ms per frame).
#pragma once
#include <math.h>
#include <stdint.h>
#include <lvgl.h>

// Draw a curved row of crisp square pixel blocks along a circular arc.
// Angles use clock convention matching fast_ring: 0 = 3 o'clock, 270 = 12 o'clock (clockwise).
// Callers using "0 = 12 o'clock" pass (deg + 270).
static inline void pixel_arc_draw(lv_draw_ctx_t *ctx, lv_point_t center, int16_t radius,
                                  int16_t block_sz, int16_t a0_deg, int16_t a1_deg,
                                  lv_color_t col, lv_opa_t opa = LV_OPA_COVER) {
  int16_t span = a1_deg - a0_deg;
  if (span <= 0 || block_sz < 2) return;
  float arc_len = 6.283185f * (float)radius * ((float)span / 360.0f);
  int16_t step = (int16_t)(block_sz + LV_MAX(4, (block_sz * 45) / 100));
  int16_t count = (int16_t)(arc_len / (float)step);
  if (count < 1) count = 1;

  lv_draw_rect_dsc_t dsc;
  lv_draw_rect_dsc_init(&dsc);
  dsc.bg_color = col;
  dsc.bg_opa = opa;
  dsc.radius = 0;

  const int16_t half = block_sz / 2;
  for (int16_t i = 0; i < count; i++) {
    float deg = (float)a0_deg + (((float)i + 0.5f) / (float)count) * (float)span;
    float rad = deg * 0.01745329f;
    int16_t cx = (int16_t)(center.x + cosf(rad) * (float)radius);
    int16_t cy = (int16_t)(center.y + sinf(rad) * (float)radius);
    lv_area_t a = {
      (lv_coord_t)(cx - half),
      (lv_coord_t)(cy - half),
      (lv_coord_t)(cx - half + block_sz - 1),
      (lv_coord_t)(cy - half + block_sz - 1)
    };
    lv_draw_rect(ctx, &dsc, &a);
  }
}

// Draw a dashed pixel horizontal divider line.
static inline void pixel_hline_draw(lv_draw_ctx_t *ctx, int16_t x0, int16_t x1, int16_t y,
                                    int16_t dash_w, int16_t dash_h, int16_t stride,
                                    lv_color_t col, lv_opa_t opa = LV_OPA_COVER) {
  lv_draw_rect_dsc_t dsc;
  lv_draw_rect_dsc_init(&dsc);
  dsc.bg_color = col;
  dsc.bg_opa = opa;
  dsc.radius = 0;
  for (int16_t x = x0; x + dash_w <= x1; x += stride) {
    lv_area_t a = { x, y, (lv_coord_t)(x + dash_w - 1), (lv_coord_t)(y + dash_h - 1) };
    lv_draw_rect(ctx, &dsc, &a);
  }
}

// Draw a dashed pixel vertical divider line.
static inline void pixel_vline_draw(lv_draw_ctx_t *ctx, int16_t x, int16_t y0, int16_t y1,
                                    int16_t dash_w, int16_t dash_h, int16_t stride,
                                    lv_color_t col, lv_opa_t opa = LV_OPA_COVER) {
  lv_draw_rect_dsc_t dsc;
  lv_draw_rect_dsc_init(&dsc);
  dsc.bg_color = col;
  dsc.bg_opa = opa;
  dsc.radius = 0;
  for (int16_t y = y0; y + dash_h <= y1; y += stride) {
    lv_area_t a = { x, y, (lv_coord_t)(x + dash_w - 1), (lv_coord_t)(y + dash_h - 1) };
    lv_draw_rect(ctx, &dsc, &a);
  }
}
