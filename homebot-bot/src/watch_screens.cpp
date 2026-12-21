// HomeBot Watch OS modular screens (Pixel-Block LED aesthetic, 466x466 round AMOLED).
#include "watch_screens.h"
#include "chonk_cat_stencils.h"
#include "pixel_ui.h"
#include "companion.h"
#include "hold_confirm.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

extern const lv_font_t hb_inter_16;
extern const lv_font_t hb_inter_20;
extern const lv_font_t hb_inter_24;
extern const lv_font_t hb_inter_32;

#define SCR 466
#define CX  233
#define CY  233

static lv_obj_t *mk_box(lv_obj_t *p) {
  lv_obj_t *o = lv_obj_create(p);
  lv_obj_remove_style_all(o);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

static lv_obj_t *mk_txt(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t hex) {
  lv_obj_t *l = lv_label_create(p);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(hex), 0);
  lv_label_set_text(l, s);
  return l;
}

static float compass_deg(float dx, float dy) {
  float a = atan2f(dx, -dy) * 57.29578f;
  return a < 0 ? a + 360.0f : a;
}

// (1. Pixel Pet retired: swipe down from home is now the Home controls stack in ui.cpp.)

// ======================================================================
// 2. RADIAL PIXEL EQUALIZER (MEDIA OVERLAY - SWIPE LEFT)
// ======================================================================

static lv_obj_t *s_eq_cv;
static uint8_t s_eq_tick = 0;
static bool s_eq_playing = false;
static uint32_t s_eq_a = 0, s_eq_b = 0;  // album-art theme; 0 = the built-in palette

void watch_eq_set_colors(uint32_t a, uint32_t b) {
  s_eq_a = a, s_eq_b = b;
  if (s_eq_cv) lv_obj_invalidate(s_eq_cv);
}

#define EQ_BARS 28
static float eq_deg(int i) { return (float)i * (360.0f / EQ_BARS) - 90.0f; }
static bool eq_gap(float deg) { return deg > 68.0f && deg < 112.0f; }  // clear cutout for the bottom MUSIC label
static int eq_height(int i, uint8_t tick, bool playing) {  // lit blocks, 1..3
  if (!playing) return 1;
  const float wave = 0.5f + 0.5f * sinf((float)tick * 0.7f + (float)i * 0.65f);
  return 1 + (int)(wave * 2.8f);
}
static lv_area_t eq_block(lv_point_t c, float deg, int k) {
  const float rad = deg * 0.01745329f, r = 172.0f + (float)k * 12.0f;
  const int16_t x = (int16_t)(c.x + cosf(rad) * r), y = (int16_t)(c.y + sinf(rad) * r);
  return {(lv_coord_t)(x - 4), (lv_coord_t)(y - 4), (lv_coord_t)(x + 4), (lv_coord_t)(y + 4)};
}

static void eq_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  const lv_point_t c = {(lv_coord_t)(o->coords.x1 + CX), (lv_coord_t)(o->coords.y1 + CY)};
  lv_draw_rect_dsc_t dsc;
  lv_draw_rect_dsc_init(&dsc);
  dsc.radius = 0;
  for (int i = 0; i < EQ_BARS; i++) {
    const float deg = eq_deg(i);
    if (eq_gap(deg)) continue;
    const int h = eq_height(i, s_eq_tick, s_eq_playing);
    uint32_t col = s_eq_a ? ((i & 1) ? s_eq_b : s_eq_a) : (i < 16) ? 0x5fd4e6 : ((i & 1) ? 0xa78bfa : 0x34d399);
    for (int k = 0; k < h; k++) {
      dsc.bg_color = lv_color_hex(col);
      dsc.bg_opa = (lv_opa_t)(s_eq_playing ? (95 + k * 55) : 55);
      const lv_area_t a = eq_block(c, deg, k);
      lv_draw_rect(ctx, &dsc, &a);
    }
  }
}

void watch_eq_build(lv_obj_t *parent) {
  s_eq_cv = mk_box(parent);
  lv_obj_set_size(s_eq_cv, SCR, SCR);
  lv_obj_clear_flag(s_eq_cv, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_eq_cv, eq_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_move_background(s_eq_cv);
}

void watch_eq_tick(bool playing) {
  const uint8_t was = s_eq_tick++;
  const bool was_playing = s_eq_playing;
  s_eq_playing = playing;
  if (!s_eq_cv) return;
  if (playing != was_playing) {  // the opacity of every block changes too
    lv_obj_invalidate(s_eq_cv);
    return;
  }
  // Repaint only the blocks that switched on or off. One area per bar: at most 25, under LVGL's
  // 32-area list (past that it falls back to the whole screen, which is what this avoids).
  const lv_point_t c = {(lv_coord_t)(s_eq_cv->coords.x1 + CX), (lv_coord_t)(s_eq_cv->coords.y1 + CY)};
  for (int i = 0; i < EQ_BARS; i++) {
    const float deg = eq_deg(i);
    if (eq_gap(deg)) continue;
    const int h0 = eq_height(i, was, playing), h1 = eq_height(i, s_eq_tick, playing);
    if (h0 == h1) continue;
    lv_area_t a = eq_block(c, deg, LV_MIN(h0, h1));
    const lv_area_t b = eq_block(c, deg, LV_MAX(h0, h1) - 1);
    _lv_area_join(&a, &a, &b);
    lv_obj_invalidate_area(s_eq_cv, &a);
  }
}

// ======================================================================
// 3. DYNAMIC TILE CAROUSEL + TILE STORE (SWIPE RIGHT)
// ======================================================================

static TileData s_tiles[HB_MAX_TILES];
static int s_tile_count = 0;
static int s_cur = 0;  // 0..s_tile_count (where s_tile_count == '+ ADD TILE' store card)
static float s_rm_temp = NAN, s_rm_hum = NAN;
static int s_rm_pm25 = -1;
static void (*s_scene_cb)(int quad) = nullptr;

static lv_obj_t *s_tc_cv, *s_tc_title, *s_tc_metric, *s_tc_sub;
static lv_obj_t *s_tc_rkey[3], *s_tc_rval[3];
static lv_obj_t *s_tc_lbl[5];

static void seed_default_tiles() {
  if (s_tile_count > 0) return;
  // Tile 0: Room Quadrants
  TileData &r = s_tiles[0];
  memset(&r, 0, sizeof r);
  strlcpy(r.id, "room", sizeof r.id);
  r.tpl = TPL_QUAD_ARCS; r.accent = 0xf2994a; r.active_quad = 1;
  const char *rl[4] = {"TEMP", "HUMIDITY", "AIR", "HOME"};  // information only: no scenes
  const uint32_t rc[4] = {0xf59e0b, 0xf2994a, 0x818cf8, 0x5fd4e6};
  for (int i = 0; i < 4; i++) { strlcpy(r.labels[i], rl[i], 10); r.colors[i] = rc[i]; }
  // Tile 1: Live System Pulse
  TileData &p = s_tiles[1];
  memset(&p, 0, sizeof p);
  strlcpy(p.id, "pulse", sizeof p.id);
  p.tpl = TPL_SPARKLINE_KV; p.accent = 0x34d399; p.pct = 22;
  strlcpy(p.title, "PULSE · MAC MINI", sizeof p.title);
  strlcpy(p.spark, "2233432345322343", sizeof p.spark);
  p.row_count = 3;
  strlcpy(p.rows[0].key, "Waiting", sizeof p.rows[0].key); strlcpy(p.rows[0].val, "sync", sizeof p.rows[0].val); p.rows[0].col = 0x34d399;
  // Tile 2: Git Streak
  TileData &g = s_tiles[2];
  memset(&g, 0, sizeof g);
  strlcpy(g.id, "git", sizeof g.id);
  g.tpl = TPL_MATRIX_GRID; g.accent = 0x39d353; g.pct = 0;
  strlcpy(g.title, "GIT STREAK", sizeof g.title);
  strlcpy(g.metric, "--", sizeof g.metric);
  strlcpy(g.sub, "Syncing GitHub...", sizeof g.sub);
  memset(g.grid, '0', 50); g.grid[50] = 0;
  // Tile 3: Mac Macros
  TileData &m = s_tiles[3];
  memset(&m, 0, sizeof m);
  strlcpy(m.id, "macros", sizeof m.id);
  m.tpl = TPL_BUTTON_RING; m.accent = 0x5fd4e6; m.btn_count = 5;
  const char *bl[5] = {"LOCK", "AWAKE", "MUTE", "DISP", "PING"};
  const char *ba[5] = {"lock", "awake", "mute", "display_sleep", "ping"};
  const uint32_t bc[5] = {0xef4444, 0x34d399, 0xf59e0b, 0x818cf8, 0x5fd4e6};
  for (int i = 0; i < 5; i++) {
    strlcpy(m.buttons[i].label, bl[i], 10);
    strlcpy(m.buttons[i].action, ba[i], 16);
    m.buttons[i].col = bc[i];
  }
  s_tile_count = 4;
}

static void tc_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  const lv_point_t c = {(lv_coord_t)(o->coords.x1 + CX), (lv_coord_t)(o->coords.y1 + CY)};
  const int total_pages = s_tile_count + 1;  // +1 for Add Tile store page

  lv_draw_rect_dsc_t rd;
  lv_draw_rect_dsc_init(&rd);
  rd.radius = 0;
  rd.bg_opa = LV_OPA_COVER;

  if (s_cur >= s_tile_count) {
    // "+ ADD TILE" (Tile Store card)
    pixel_arc_draw(ctx, c, 208, 8, 0, 360, lv_color_hex(0x2c2e3b), LV_OPA_COVER);
    rd.bg_color = lv_color_hex(0x34d399);
    lv_area_t v = {(lv_coord_t)(c.x - 10), (lv_coord_t)(c.y - 68), (lv_coord_t)(c.x + 9), (lv_coord_t)(c.y + 27)};
    lv_area_t h = {(lv_coord_t)(c.x - 48), (lv_coord_t)(c.y - 30), (lv_coord_t)(c.x + 47), (lv_coord_t)(c.y - 11)};
    lv_draw_rect(ctx, &rd, &v);
    lv_draw_rect(ctx, &rd, &h);
  } else {
    const TileData &td = s_tiles[s_cur];
    if (td.tpl == TPL_QUAD_ARCS) {
      static const int16_t A0[4] = {235, 325, 55, 145};
      for (int i = 0; i < 4; i++) {
        bool on = (i == td.active_quad);
        pixel_arc_draw(ctx, c, 206, on ? 15 : 9, A0[i], A0[i] + 70, lv_color_hex(td.colors[i]), on ? LV_OPA_COVER : 75);
      }
    } else if (td.tpl == TPL_SPARKLINE_KV) {
      pixel_arc_draw(ctx, c, 212, 8, 120, 420, lv_color_hex(0x22242c), 180);
      pixel_arc_draw(ctx, c, 212, 8, 120, (int16_t)(120 + (300 * LV_CLAMP(0, td.pct, 100)) / 100), lv_color_hex(td.accent), LV_OPA_COVER);
      int n = (int)strlen(td.spark);
      if (n > 16) n = 16;
      for (int i = 0; i < n; i++) {
        int blocks = LV_CLAMP(1, td.spark[i] - '0', 6);
        int16_t x = (int16_t)(c.x - 128 + i * 16);
        for (int b = 0; b < blocks; b++) {
          rd.bg_color = lv_color_hex(b >= 4 ? 0xf59e0b : td.accent);
          lv_area_t ba = {x, (lv_coord_t)(c.y - 36 - b * 13), (lv_coord_t)(x + 11), (lv_coord_t)(c.y - 27 - b * 13)};
          lv_draw_rect(ctx, &rd, &ba);
        }
      }
      pixel_hline_draw(ctx, c.x - 134, c.x + 134, c.y - 12, 6, 3, 14, lv_color_hex(0x2a2c38), LV_OPA_COVER);
    } else if (td.tpl == TPL_MATRIX_GRID) {
      static const uint32_t PAL[5] = {0x181a22, 0x0e4429, 0x006d32, 0x26a641, 0x39d353};
      pixel_arc_draw(ctx, c, 212, 9, 100, 440, lv_color_hex(0x22242c), 180);
      if (td.pct > 0) pixel_arc_draw(ctx, c, 212, 9, 100, (int16_t)(100 + (340 * LV_CLAMP(0, td.pct, 100)) / 100), lv_color_hex(td.accent), LV_OPA_COVER);
      const int16_t sz = 18, gap = 6;
      const int16_t x0 = c.x - (10 * sz + 9 * gap) / 2;
      const int16_t y0 = c.y - 92;
      for (int r = 0; r < 5; r++) {
        for (int col = 0; col < 10; col++) {
          int idx = r * 10 + col;
          int lvl = (td.grid[idx] >= '0' && td.grid[idx] <= '4') ? (td.grid[idx] - '0') : 0;
          rd.bg_color = lv_color_hex(PAL[lvl]);
          lv_area_t ca = {(lv_coord_t)(x0 + col * (sz + gap)), (lv_coord_t)(y0 + r * (sz + gap)),
                          (lv_coord_t)(x0 + col * (sz + gap) + sz - 1), (lv_coord_t)(y0 + r * (sz + gap) + sz - 1)};
          lv_draw_rect(ctx, &rd, &ca);
        }
      }
    } else if (td.tpl == TPL_BUTTON_RING) {
      for (int i = 0; i < td.btn_count && i < 5; i++) {
        float rad = ((float)i * 72.0f - 90.0f) * 0.01745329f;
        int16_t bx = (int16_t)(c.x + cosf(rad) * 144.0f);
        int16_t by = (int16_t)(c.y + sinf(rad) * 144.0f);
        lv_draw_rect_dsc_t bd;
        lv_draw_rect_dsc_init(&bd);
        bd.bg_color = lv_color_hex(0x14161e);
        bd.bg_opa = LV_OPA_COVER;
        bd.border_color = lv_color_hex(td.buttons[i].col);
        bd.border_width = 2;
        bd.border_opa = LV_OPA_COVER;
        bd.radius = 0;
        lv_area_t ba = {(lv_coord_t)(bx - 38), (lv_coord_t)(by - 22), (lv_coord_t)(bx + 37), (lv_coord_t)(by + 21)};
        lv_draw_rect(ctx, &bd, &ba);
      }
      chonk_draw_centered(ctx, CHONK_WORKING_0, c.x, c.y, 7, lv_color_hex(0xe07a5f), lv_color_hex(0xffd166), false);
    } else {
      // TPL_METRIC_RING
      pixel_arc_draw(ctx, c, 208, 13, 0, 360, lv_color_hex(0x22242c), 180);
      if (td.pct > 0) pixel_arc_draw(ctx, c, 208, 13, 270, (int16_t)(270 + (360 * LV_CLAMP(0, td.pct, 100)) / 100), lv_color_hex(td.accent), LV_OPA_COVER);
    }
  }

  // Galaxy Watch-style top pagination pixel dots (last dot = Tile Store)
  const int16_t sp = 14;
  const int16_t w = (int16_t)((total_pages - 1) * sp);
  for (int i = 0; i < total_pages; i++) {
    int16_t dx = (int16_t)(c.x - w / 2 + i * sp);
    int16_t ds = (i == s_cur) ? 8 : 5;
    rd.bg_color = lv_color_hex(i == s_cur ? 0xf3ece5 : (i == s_tile_count ? 0x34d399 : 0x323442));
    lv_area_t da = {(lv_coord_t)(dx - ds / 2), (lv_coord_t)(c.y - 186 - ds / 2),
                    (lv_coord_t)(dx - ds / 2 + ds - 1), (lv_coord_t)(c.y - 186 - ds / 2 + ds - 1)};
    lv_draw_rect(ctx, &rd, &da);
  }
}

static void tc_fire(int arg) {  // arg = tile << 8 | action, so the action is the one that was held
  const int tile = arg >> 8, k = arg & 0xff;
  if (tile >= s_tile_count) return;
  TileData &td = s_tiles[tile];
  if (td.tpl == TPL_QUAD_ARCS) {
    td.active_quad = (uint8_t)k;
    if (s_scene_cb) s_scene_cb(k);
    watch_tiles_render();
  } else if (td.tpl == TPL_BUTTON_RING && k < td.btn_count) {
    companion_tile_action(td.id, td.buttons[k].action);
  }
}

// Tiles whose taps change the house (Room scenes) or the Mac (macros) need press-and-hold.
static void tc_event_cb(lv_event_t *e) {
  if (lv_event_get_code(e) != LV_EVENT_PRESSED) return hold_confirm_event(e);
  if (s_cur >= s_tile_count) return;
  lv_point_t p;
  lv_indev_get_point(lv_indev_get_act(), &p);
  TileData &td = s_tiles[s_cur];
  float a = compass_deg((float)(p.x - CX), (float)(p.y - CY));
  const float r = sqrtf((float)((p.x - CX) * (p.x - CX) + (p.y - CY) * (p.y - CY)));
  if (td.tpl == TPL_QUAD_ARCS) {
    if (!s_scene_cb) return;  // scenes are retired: the Room tile is read-only
    if (r < 120) return;  // the centre (temperature, air) is information, not a scene button
    int q = (a >= 315 || a < 45) ? 0 : (a < 135) ? 1 : (a < 225) ? 2 : 3;
    hold_confirm_press(p, td.colors[q], td.labels[q][0] ? td.labels[q] : "SCENE", tc_fire, s_cur << 8 | q);
  } else if (td.tpl == TPL_BUTTON_RING && td.btn_count > 0) {
    int idx = ((int)((a + 36.0f) / 72.0f)) % td.btn_count;
    // Only a press on (or just around) the drawn button counts. Same geometry as tc_draw_cb.
    const float rad = ((float)idx * 72.0f - 90.0f) * 0.01745329f;
    const float bx = CX + cosf(rad) * 144.0f, by = CY + sinf(rad) * 144.0f;
    if (fabsf(p.x - bx) > 38 + 16 || fabsf(p.y - by) > 22 + 16) return;
    hold_confirm_press(p, td.buttons[idx].col, td.buttons[idx].label, tc_fire, s_cur << 8 | idx);
  }
}

void watch_tiles_build(lv_obj_t *parent) {
  seed_default_tiles();
  s_tc_cv = mk_box(parent);
  lv_obj_set_size(s_tc_cv, SCR, SCR);
  lv_obj_set_style_bg_color(s_tc_cv, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(s_tc_cv, LV_OPA_COVER, 0);
  lv_obj_add_flag(s_tc_cv, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_tc_cv, tc_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_add_event_cb(s_tc_cv, tc_event_cb, LV_EVENT_ALL, nullptr);

  s_tc_title = mk_txt(s_tc_cv, "", &hb_inter_16, 0x34d399);
  lv_obj_align(s_tc_title, LV_ALIGN_CENTER, 0, -130);
  s_tc_metric = mk_txt(s_tc_cv, "", &hb_inter_32, 0xf3ece5);
  lv_obj_align(s_tc_metric, LV_ALIGN_CENTER, 0, 0);
  s_tc_sub = mk_txt(s_tc_cv, "", &hb_inter_16, 0x8b8580);
  lv_obj_align(s_tc_sub, LV_ALIGN_CENTER, 0, 108);

  for (int i = 0; i < 3; i++) {
    s_tc_rkey[i] = mk_txt(s_tc_cv, "", &hb_inter_16, 0xdcd6d0);
    lv_obj_align(s_tc_rkey[i], LV_ALIGN_CENTER, -56, 20 + i * 36);
    s_tc_rval[i] = mk_txt(s_tc_cv, "", &hb_inter_16, 0x34d399);
    lv_obj_align(s_tc_rval[i], LV_ALIGN_CENTER, 88, 20 + i * 36);
  }
  for (int i = 0; i < 5; i++) {
    s_tc_lbl[i] = mk_txt(s_tc_cv, "", &hb_inter_16, 0xf3ece5);
  }
  watch_tiles_render();
}

void watch_tiles_render() {
  if (!s_tc_cv) return;
  lv_obj_add_flag(s_tc_title, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(s_tc_metric, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(s_tc_sub, LV_OBJ_FLAG_HIDDEN);
  for (int i = 0; i < 3; i++) {
    lv_obj_add_flag(s_tc_rkey[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_tc_rval[i], LV_OBJ_FLAG_HIDDEN);
  }
  for (int i = 0; i < 5; i++) lv_obj_add_flag(s_tc_lbl[i], LV_OBJ_FLAG_HIDDEN);

  if (s_cur >= s_tile_count) {
    lv_label_set_text(s_tc_metric, "ADD TILE");
    lv_obj_align(s_tc_metric, LV_ALIGN_CENTER, 0, 68);
    lv_obj_clear_flag(s_tc_metric, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_tc_sub, "Open 127.0.0.1:8346 on Mac");
    lv_obj_set_style_text_color(s_tc_sub, lv_color_hex(0x8b8580), 0);
    lv_obj_align(s_tc_sub, LV_ALIGN_CENTER, 0, 108);
    lv_obj_clear_flag(s_tc_sub, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(s_tc_cv);
    return;
  }

  const TileData &td = s_tiles[s_cur];
  char buf[48];
  if (td.tpl == TPL_QUAD_ARCS) {
    const int q = td.active_quad & 3;
    lv_label_set_text(s_tc_title, s_scene_cb ? td.labels[q] : (td.title[0] ? td.title : "ROOM"));
    lv_obj_set_style_text_color(s_tc_title, lv_color_hex(td.colors[q]), 0);
    lv_obj_align(s_tc_title, LV_ALIGN_CENTER, 0, -56);
    lv_obj_clear_flag(s_tc_title, LV_OBJ_FLAG_HIDDEN);
    if (!isnan(s_rm_temp)) snprintf(buf, sizeof buf, "%.0f\xC2\xB0", s_rm_temp);
    else snprintf(buf, sizeof buf, "--\xC2\xB0");
    lv_label_set_text(s_tc_metric, buf);
    lv_obj_align(s_tc_metric, LV_ALIGN_CENTER, 0, -6);
    lv_obj_clear_flag(s_tc_metric, LV_OBJ_FLAG_HIDDEN);
    if (s_rm_pm25 >= 0 && !isnan(s_rm_hum)) snprintf(buf, sizeof buf, "AIR %d \xC2\xB7 HUM %.0f%%", s_rm_pm25, s_rm_hum);
    else if (s_rm_pm25 >= 0) snprintf(buf, sizeof buf, "AIR %d", s_rm_pm25);
    else snprintf(buf, sizeof buf, "ROOM CALM");
    lv_label_set_text(s_tc_sub, buf);
    lv_obj_set_style_text_color(s_tc_sub, lv_color_hex(0x5fd4e6), 0);
    lv_obj_align(s_tc_sub, LV_ALIGN_CENTER, 0, 38);
    lv_obj_clear_flag(s_tc_sub, LV_OBJ_FLAG_HIDDEN);
    static const int16_t LX[4] = {0, 144, 0, -148};
    static const int16_t LY[4] = {-142, 0, 158, 0};
    for (int i = 0; i < 4; i++) {
      lv_label_set_text(s_tc_lbl[i], td.labels[i]);
      lv_obj_set_style_text_color(s_tc_lbl[i], lv_color_hex(i == q ? td.colors[i] : 0x7a7672), 0);
      lv_obj_align(s_tc_lbl[i], LV_ALIGN_CENTER, LX[i], LY[i]);
      lv_obj_clear_flag(s_tc_lbl[i], LV_OBJ_FLAG_HIDDEN);
    }
  } else if (td.tpl == TPL_SPARKLINE_KV) {
    lv_label_set_text(s_tc_title, td.title);
    lv_obj_set_style_text_color(s_tc_title, lv_color_hex(td.accent), 0);
    lv_obj_align(s_tc_title, LV_ALIGN_CENTER, 0, -134);
    lv_obj_clear_flag(s_tc_title, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < td.row_count && i < 3; i++) {
      lv_label_set_text(s_tc_rkey[i], td.rows[i].key);
      lv_label_set_text(s_tc_rval[i], td.rows[i].val);
      lv_obj_set_style_text_color(s_tc_rval[i], lv_color_hex(td.rows[i].col), 0);
      lv_obj_clear_flag(s_tc_rkey[i], LV_OBJ_FLAG_HIDDEN);
      lv_obj_clear_flag(s_tc_rval[i], LV_OBJ_FLAG_HIDDEN);
    }
  } else if (td.tpl == TPL_MATRIX_GRID) {
    lv_label_set_text(s_tc_title, td.title);
    lv_obj_set_style_text_color(s_tc_title, lv_color_hex(td.accent), 0);
    lv_obj_align(s_tc_title, LV_ALIGN_CENTER, 0, -128);
    lv_obj_clear_flag(s_tc_title, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_tc_metric, td.metric);
    lv_obj_align(s_tc_metric, LV_ALIGN_CENTER, 0, 74);
    lv_obj_clear_flag(s_tc_metric, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_tc_sub, td.sub);
    lv_obj_set_style_text_color(s_tc_sub, lv_color_hex(0x8b8580), 0);
    lv_obj_align(s_tc_sub, LV_ALIGN_CENTER, 0, 114);
    lv_obj_clear_flag(s_tc_sub, LV_OBJ_FLAG_HIDDEN);
  } else if (td.tpl == TPL_BUTTON_RING) {
    for (int i = 0; i < td.btn_count && i < 5; i++) {
      float rad = ((float)i * 72.0f - 90.0f) * 0.01745329f;
      lv_label_set_text(s_tc_lbl[i], td.buttons[i].label);
      lv_obj_set_style_text_color(s_tc_lbl[i], lv_color_hex(0xf3ece5), 0);
      lv_obj_align(s_tc_lbl[i], LV_ALIGN_CENTER, (lv_coord_t)lroundf(cosf(rad) * 144.0f), (lv_coord_t)lroundf(sinf(rad) * 144.0f));
      lv_obj_clear_flag(s_tc_lbl[i], LV_OBJ_FLAG_HIDDEN);
    }
  } else {
    lv_label_set_text(s_tc_title, td.title);
    lv_obj_set_style_text_color(s_tc_title, lv_color_hex(td.accent), 0);
    lv_obj_align(s_tc_title, LV_ALIGN_CENTER, 0, -96);
    lv_obj_clear_flag(s_tc_title, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_tc_metric, td.metric);
    lv_obj_align(s_tc_metric, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(s_tc_metric, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_tc_sub, td.sub);
    lv_obj_set_style_text_color(s_tc_sub, lv_color_hex(0x9b9590), 0);
    lv_obj_align(s_tc_sub, LV_ALIGN_CENTER, 0, 62);
    lv_obj_clear_flag(s_tc_sub, LV_OBJ_FLAG_HIDDEN);
  }
  lv_obj_invalidate(s_tc_cv);
}

void watch_tiles_set_meta(int count) {
  s_tile_count = LV_CLAMP(0, count, HB_MAX_TILES);
  if (s_cur > s_tile_count) s_cur = s_tile_count;
  watch_tiles_render();
}

void watch_tiles_upsert(const TileData &tile) {
  if (tile.idx >= HB_MAX_TILES) return;
  s_tiles[tile.idx] = tile;
  if (tile.total > 0) s_tile_count = LV_CLAMP(1, (int)tile.total, HB_MAX_TILES);
  if (s_cur == tile.idx) watch_tiles_render();
}

void watch_tiles_set_room(float temp_c, float hum_pct, int pm25, void (*scene_cb)(int quad)) {
  s_rm_temp = temp_c;
  s_rm_hum = hum_pct;
  s_rm_pm25 = pm25;
  if (scene_cb) s_scene_cb = scene_cb;
  if (s_cur < s_tile_count && s_tiles[s_cur].tpl == TPL_QUAD_ARCS) watch_tiles_render();
}

bool watch_tiles_next() {
  if (s_cur < s_tile_count) {
    s_cur++;
    watch_tiles_render();
    return true;
  }
  return false;
}

bool watch_tiles_prev() {
  if (s_cur > 0) {
    s_cur--;
    watch_tiles_render();
    return true;
  }
  return false;
}

void watch_tiles_goto(int idx) {
  s_cur = LV_CLAMP(0, idx, s_tile_count);
  watch_tiles_render();
}

void watch_tiles_tick() {
  if (s_tc_cv) lv_obj_invalidate(s_tc_cv);
}

int watch_tiles_current() { return s_cur; }
int watch_tiles_count() { return s_tile_count + 1; }
