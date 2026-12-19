// Press-and-hold to confirm. See hold_confirm.h.
#include "hold_confirm.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "fast_ring.h"
#include "fonts/hb_fonts.h"

#define RING_D 168  // the confirm ring's box: a 168 px partial redraw per frame, not the screen

static lv_obj_t *s_obj, *s_hold_l, *s_name_l;
static lv_timer_t *s_timer;
static lv_point_t s_p0;
static uint32_t s_t0;
static uint16_t s_prog;  // 0..1000
static lv_color_t s_col;
static hold_fire_fn s_fire;
static int s_arg;
static char s_label[24];
static bool s_active;
static void (*s_hint)(const char *);

void hold_confirm_set_hint(void (*hint)(const char *)) { s_hint = hint; }
bool hold_confirm_active() { return s_active; }

static void draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_area_t a;
  lv_obj_get_coords(lv_event_get_target(e), &a);
  const lv_point_t c = {(lv_coord_t)((a.x1 + a.x2) / 2), (lv_coord_t)((a.y1 + a.y2) / 2)};
  fast_ring_disc(ctx, c.x, c.y, RING_D / 2.0f, lv_color_hex(0x000000), LV_OPA_COVER);
  fast_ring_draw(ctx, c, RING_D / 2 - 4, 10, 0, 360, lv_color_hex(0x2A262C), LV_OPA_COVER, false);
  if (s_prog > 0)
    fast_ring_draw(ctx, c, RING_D / 2 - 4, 10, 270, 270 + (int32_t)s_prog * 360 / 1000, s_col, LV_OPA_COVER, true);
}

static void build() {
  s_obj = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_obj);
  lv_obj_set_size(s_obj, RING_D, RING_D);
  lv_obj_center(s_obj);
  lv_obj_clear_flag(s_obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_obj, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(s_obj, draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  s_hold_l = lv_label_create(s_obj);
  lv_obj_set_style_text_font(s_hold_l, &hb_inter_16, 0);
  lv_obj_set_style_text_color(s_hold_l, lv_color_hex(0x948C86), 0);
  lv_label_set_text(s_hold_l, "HOLD");
  lv_obj_align(s_hold_l, LV_ALIGN_CENTER, 0, -30);
  s_name_l = lv_label_create(s_obj);
  lv_obj_set_style_text_font(s_name_l, &hb_inter_24, 0);
  lv_obj_set_width(s_name_l, RING_D - 36);  // long names ("WORKSTATION OFF") wrap to two lines
  lv_obj_set_style_text_align(s_name_l, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(s_name_l, LV_LABEL_LONG_WRAP);
  lv_obj_align(s_name_l, LV_ALIGN_CENTER, 0, 14);
}

static void stop() {
  s_active = false;
  if (s_timer) lv_timer_del(s_timer), s_timer = nullptr;
  if (s_obj) lv_obj_add_flag(s_obj, LV_OBJ_FLAG_HIDDEN);
}

static void tick_cb(lv_timer_t *) {
  const uint32_t el = lv_tick_elaps(s_t0);
  s_prog = (uint16_t)(el >= HOLD_CONFIRM_MS ? 1000 : el * 1000 / HOLD_CONFIRM_MS);
  lv_obj_invalidate(s_obj);
  if (s_prog < 1000) return;
  hold_fire_fn fire = s_fire;
  const int arg = s_arg;
  stop();
  if (fire) fire(arg);
}

void hold_confirm_press(lv_point_t p, uint32_t color, const char *label, hold_fire_fn fire, int arg) {
  if (!s_obj) build();
  stop();
  s_p0 = p;
  s_t0 = lv_tick_get();
  s_prog = 0;
  s_col = lv_color_hex(color);
  s_fire = fire;
  s_arg = arg;
  snprintf(s_label, sizeof s_label, "%s", label ? label : "");
  lv_label_set_text(s_name_l, s_label);
  // a long name drops to the small font, so it wraps at the space, not mid-word
  lv_obj_set_style_text_font(s_name_l, strlen(s_label) > 9 ? &hb_inter_16 : &hb_inter_24, 0);
  lv_obj_set_style_text_color(s_name_l, s_col, 0);
  lv_obj_clear_flag(s_obj, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_obj);
  s_active = true;
  s_timer = lv_timer_create(tick_cb, 30, nullptr);
}

void hold_confirm_cancel() { stop(); }

void hold_confirm_event(lv_event_t *e) {
  if (!s_active) return;
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_PRESSING) {
    lv_point_t p;
    lv_indev_get_point(lv_indev_get_act(), &p);
    const int dx = p.x - s_p0.x, dy = p.y - s_p0.y;
    if (dx * dx + dy * dy > HOLD_SLOP_PX * HOLD_SLOP_PX) stop();  // sliding away: not a hold
  } else if (code == LV_EVENT_RELEASED) {
    stop();  // let go before the ring filled
    if (s_hint) {
      char b[40];
      snprintf(b, sizeof b, "Hold to confirm \xC2\xB7 %s", s_label);
      s_hint(b);
    }
  } else if (code == LV_EVENT_PRESS_LOST) {
    stop();  // swiped away
  }
}
