// HomeBot Watch OS modular screens (Pixel-Block LED aesthetic, 466x466 round AMOLED).
#include "watch_screens.h"
#include "chonk_cat_stencils.h"
#include "pixel_ui.h"
#include "companion.h"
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

// ======================================================================
// 1. PIXEL PET / DESK BUDDY (SWIPE DOWN - FIXED)
// ======================================================================

static lv_obj_t *s_pet_cv, *s_pet_lbl;
static uint8_t s_pet_tick = 0;
static uint8_t s_pet_xp = 72;
static uint32_t s_pet_happy_until = 0;
static char s_pet_status[28] = "BUDDY LVL 7";

static void pet_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  const lv_point_t c = {(lv_coord_t)(o->coords.x1 + CX), (lv_coord_t)(o->coords.y1 + CY)};

  // Focus XP Pixel-Block ring
  pixel_arc_draw(ctx, c, 212, 9, -80, 260, lv_color_hex(0x22242c), 180);
  pixel_arc_draw(ctx, c, 212, 9, -80, (int16_t)(-80 + (340 * s_pet_xp) / 100), lv_color_hex(0x34d399), LV_OPA_COVER);

  // Dashed pixel floor
  pixel_hline_draw(ctx, c.x - 140, c.x + 140, c.y + 46, 8, 5, 14, lv_color_hex(0x2a2c38), LV_OPA_COVER);

  // Bouncing golden pixel toy ball
  static const int8_t BX[8] = {72, 86, 98, 88, 70, 56, 48, 60};
  static const int8_t BY[8] = {28, 12, 4, 18, 30, 14, 6, 18};
  int16_t bx = c.x + BX[s_pet_tick & 7];
  int16_t by = c.y + BY[s_pet_tick & 7];
  lv_draw_rect_dsc_t dsc;
  lv_draw_rect_dsc_init(&dsc);
  dsc.bg_opa = LV_OPA_COVER;
  dsc.bg_color = lv_color_hex(0xffd166);
  dsc.radius = 0;
  lv_area_t ball = {(lv_coord_t)(bx - 8), (lv_coord_t)(by - 8), (lv_coord_t)(bx + 7), (lv_coord_t)(by + 7)};
  lv_draw_rect(ctx, &dsc, &ball);

  // Hopping Stepped Chonk Cat
  const bool excited = (int32_t)(lv_tick_get() - s_pet_happy_until) < 0;
  const int16_t hop = excited ? ((s_pet_tick & 1) ? -22 : -6) : ((s_pet_tick & 1) ? -6 : 0);
  ChonkFrameId fid = excited ? ((s_pet_tick & 1) ? CHONK_HAPPY_1 : CHONK_HAPPY_0)
                             : ((s_pet_tick & 1) ? CHONK_IDLE_1 : CHONK_IDLE_0);
  chonk_draw_centered(ctx, fid, c.x - 32, c.y - 16 + hop, 12,
                      lv_color_hex(excited ? 0xffd166 : 0xe07a5f),
                      lv_color_hex(excited ? 0x34d399 : 0xffd166), false);
}

static void pet_btn_cb(lv_event_t *e) {
  int idx = (int)(intptr_t)lv_event_get_user_data(e);
  static const char *const MSG[3] = {"PURR!", "PLAY!", "BREW!"};
  snprintf(s_pet_status, sizeof s_pet_status, "LVL 7 · %s", MSG[idx % 3]);
  if (s_pet_lbl) lv_label_set_text(s_pet_lbl, s_pet_status);
  s_pet_xp = (uint8_t)LV_MIN(100, s_pet_xp + 5);
  s_pet_happy_until = lv_tick_get() + 1800;
  if (s_pet_cv) lv_obj_invalidate(s_pet_cv);
}

void watch_pet_build(lv_obj_t *parent) {
  s_pet_cv = mk_box(parent);
  lv_obj_set_size(s_pet_cv, SCR, SCR);
  lv_obj_set_style_bg_color(s_pet_cv, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(s_pet_cv, LV_OPA_COVER, 0);
  lv_obj_add_event_cb(s_pet_cv, pet_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);

  s_pet_lbl = mk_txt(s_pet_cv, s_pet_status, &hb_inter_16, 0x34d399);
  lv_obj_align(s_pet_lbl, LV_ALIGN_CENTER, 0, -134);

  static const char *const LBL[3] = {"PET", "PLAY", "BREW"};
  static const uint32_t COL[3] = {0xf472b6, 0xffd166, 0x60a5fa};
  static const int16_t BX[3] = {-96, 0, 96};
  for (int i = 0; i < 3; i++) {
    lv_obj_t *b = mk_box(s_pet_cv);
    lv_obj_set_size(b, 80, 40);
    lv_obj_align(b, LV_ALIGN_CENTER, BX[i], 102);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x14151c), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(COL[i]), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, pet_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    lv_obj_t *t = mk_txt(b, LBL[i], &hb_inter_16, COL[i]);
    lv_obj_center(t);
  }
}

void watch_pet_tick() {
  s_pet_tick++;
  if (s_pet_cv) lv_obj_invalidate(s_pet_cv);
}

// ======================================================================
// 2. RADIAL PIXEL EQUALIZER (MEDIA OVERLAY - SWIPE LEFT)
// ======================================================================

static lv_obj_t *s_eq_cv;
static uint8_t s_eq_tick = 0;
static bool s_eq_playing = false;

static void eq_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  const lv_point_t c = {(lv_coord_t)(o->coords.x1 + CX), (lv_coord_t)(o->coords.y1 + CY)};
  const int bars = 28;
  lv_draw_rect_dsc_t dsc;
  lv_draw_rect_dsc_init(&dsc);
  dsc.radius = 0;
  for (int i = 0; i < bars; i++) {
    float deg = (float)i * (360.0f / bars) - 90.0f;
    if (deg > 68.0f && deg < 112.0f) continue;  // leave clear cutout for bottom MUSIC label
    float rad = deg * 0.01745329f;
    float wave = 0.5f + 0.5f * sinf((float)s_eq_tick * 0.7f + (float)i * 0.65f);
    int h = s_eq_playing ? (1 + (int)(wave * 2.8f)) : 1;
    uint32_t col = (i < 16) ? 0x5fd4e6 : ((i & 1) ? 0xa78bfa : 0x34d399);
    for (int k = 0; k < h; k++) {
      float r = 172.0f + (float)k * 12.0f;
      int16_t x = (int16_t)(c.x + cosf(rad) * r);
      int16_t y = (int16_t)(c.y + sinf(rad) * r);
      dsc.bg_color = lv_color_hex(col);
      dsc.bg_opa = (lv_opa_t)(s_eq_playing ? (95 + k * 55) : 55);
      lv_area_t a = {(lv_coord_t)(x - 4), (lv_coord_t)(y - 4), (lv_coord_t)(x + 4), (lv_coord_t)(y + 4)};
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
  s_eq_playing = playing;
  s_eq_tick++;
  if (s_eq_cv) lv_obj_invalidate(s_eq_cv);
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
  const char *rl[4] = {"WORK", "MOVIE", "SLEEP", "AIR"};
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

static void tc_tap_cb(lv_event_t *) {
  if (s_cur >= s_tile_count) return;
  lv_point_t p;
  lv_indev_get_point(lv_indev_get_act(), &p);
  TileData &td = s_tiles[s_cur];
  float a = compass_deg((float)(p.x - CX), (float)(p.y - CY));
  if (td.tpl == TPL_QUAD_ARCS) {
    int q = (a >= 315 || a < 45) ? 0 : (a < 135) ? 1 : (a < 225) ? 2 : 3;
    td.active_quad = (uint8_t)q;
    if (s_scene_cb) s_scene_cb(q);
    watch_tiles_render();
  } else if (td.tpl == TPL_BUTTON_RING && td.btn_count > 0) {
    int idx = ((int)((a + 36.0f) / 72.0f)) % td.btn_count;
    companion_tile_action(td.id, td.buttons[idx].action);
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
  lv_obj_add_event_cb(s_tc_cv, tc_tap_cb, LV_EVENT_CLICKED, nullptr);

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
    lv_label_set_text(s_tc_title, td.labels[q]);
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
