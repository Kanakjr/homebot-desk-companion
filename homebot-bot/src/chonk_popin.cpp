// Stepped Chonk Cat pop-in layer on lv_layer_top().
// Uses 12x10 rect bitmasks from chonk_cat_stencils.h — < 1 ms/frame partial redraw.
#include "chonk_popin.h"
#include "chonk_cat_stencils.h"
#include <string.h>

extern const lv_font_t hb_inter_16;

static lv_obj_t *s_wrap = nullptr;
static lv_obj_t *s_bubble = nullptr;
static lv_obj_t *s_label = nullptr;
static lv_obj_t *s_cat = nullptr;
static lv_timer_t *s_anim_timer = nullptr;
static lv_timer_t *s_hide_timer = nullptr;
static PopinEvent s_ev{};
static void (*s_on_tap)(const PopinEvent &) = nullptr;

void chonk_popin_set_on_tap(void (*fn)(const PopinEvent &)) { s_on_tap = fn; }

// How long a pop-in stays: something that waits on the user stays until it is seen (or replaced).
static uint32_t popin_ms(const PopinEvent &ev) {
  if (!strcmp(ev.kind, "agent_waiting")) return 45000;
  if (!strcmp(ev.kind, "build_fail") || !strcmp(ev.kind, "hot")) return 15000;
  if (!strcmp(ev.kind, "recap")) return 30000;
  return 6000;
}

static ChonkFrameId s_frames[2] = { CHONK_IDLE_0, CHONK_IDLE_1 };
static uint8_t s_fidx = 0;
static lv_color_t s_body_col;
static lv_color_t s_spark_col;

static void cat_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *obj = lv_event_get_target(e);
  lv_area_t a;
  lv_obj_get_coords(obj, &a);
  int16_t cx = (a.x1 + a.x2) / 2;
  int16_t cy = (a.y1 + a.y2) / 2;
  chonk_draw_centered(ctx, s_frames[s_fidx], cx, cy, 5, s_body_col, s_spark_col, false);
}

static void anim_cb(lv_timer_t *) {
  if (!s_cat || lv_obj_has_flag(s_wrap, LV_OBJ_FLAG_HIDDEN)) return;
  s_fidx ^= 1;
  lv_obj_invalidate(s_cat);
}

static void hide_cb(lv_timer_t *) {
  chonk_popin_dismiss();
}

static void tap_cb(lv_event_t *) {
  const PopinEvent ev = s_ev;
  chonk_popin_dismiss();
  if (s_on_tap) s_on_tap(ev);  // e.g. open the card it is about (Crew for an agent waiting)
}

void chonk_popin_init() {
  if (s_wrap) return;
  s_body_col = lv_color_hex(0xe07a5f);
  s_spark_col = lv_color_hex(0xffd166);

  s_wrap = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_wrap);
  lv_obj_set_size(s_wrap, 340, 118);
  lv_obj_align(s_wrap, LV_ALIGN_BOTTOM_MID, 0, -10);
  lv_obj_add_flag(s_wrap, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_wrap, tap_cb, LV_EVENT_CLICKED, nullptr);

  s_bubble = lv_obj_create(s_wrap);
  lv_obj_remove_style_all(s_bubble);
  lv_obj_set_size(s_bubble, 290, 40);
  lv_obj_align(s_bubble, LV_ALIGN_TOP_MID, 0, 0);
  lv_obj_set_style_bg_color(s_bubble, lv_color_hex(0x101118), 0);
  lv_obj_set_style_bg_opa(s_bubble, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(s_bubble, s_body_col, 0);
  lv_obj_set_style_border_width(s_bubble, 2, 0);
  lv_obj_set_style_radius(s_bubble, 4, 0);
  // lv_obj_create children are clickable by default and would swallow the tap meant for s_wrap.
  lv_obj_clear_flag(s_bubble, LV_OBJ_FLAG_CLICKABLE);

  s_label = lv_label_create(s_bubble);
  lv_obj_set_style_text_font(s_label, &hb_inter_16, 0);
  lv_obj_set_style_text_color(s_label, lv_color_hex(0xf3ece5), 0);
  lv_label_set_long_mode(s_label, LV_LABEL_LONG_DOT);
  lv_obj_set_width(s_label, 276);
  lv_obj_set_style_text_align(s_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_center(s_label);

  s_cat = lv_obj_create(s_wrap);
  lv_obj_remove_style_all(s_cat);
  lv_obj_set_size(s_cat, 76, 66);
  lv_obj_align(s_cat, LV_ALIGN_BOTTOM_MID, 0, -4);
  lv_obj_add_event_cb(s_cat, cat_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_clear_flag(s_cat, LV_OBJ_FLAG_CLICKABLE);

  s_anim_timer = lv_timer_create(anim_cb, 260, nullptr);
  lv_timer_pause(s_anim_timer);
}

void chonk_popin_show(const PopinEvent &ev, uint32_t accent_hex) {
  if (!s_wrap) chonk_popin_init();
  s_body_col = lv_color_hex(accent_hex);
  lv_obj_set_style_border_color(s_bubble, s_body_col, 0);
  lv_label_set_text(s_label, ev.text[0] ? ev.text : "Update");

  if (!strcmp(ev.mood, "happy")) {
    s_frames[0] = CHONK_HAPPY_0;
    s_frames[1] = CHONK_HAPPY_1;
  } else if (!strcmp(ev.mood, "surprised")) {
    s_frames[0] = CHONK_WAITING_0;
    s_frames[1] = CHONK_WAITING_1;
  } else if (!strcmp(ev.mood, "worried")) {
    s_frames[0] = CHONK_WORRIED;
    s_frames[1] = CHONK_ERROR;
  } else {
    s_frames[0] = CHONK_IDLE_0;
    s_frames[1] = CHONK_IDLE_1;
  }

  s_fidx = 0;
  lv_obj_clear_flag(s_wrap, LV_OBJ_FLAG_HIDDEN);
  lv_obj_invalidate(s_wrap);
  lv_timer_resume(s_anim_timer);

  if (s_hide_timer) lv_timer_del(s_hide_timer);
  s_ev = ev;
  s_hide_timer = lv_timer_create(hide_cb, popin_ms(ev), nullptr);
  lv_timer_set_repeat_count(s_hide_timer, 1);
}

void chonk_popin_dismiss() {
  if (!s_wrap) return;
  lv_obj_add_flag(s_wrap, LV_OBJ_FLAG_HIDDEN);
  if (s_anim_timer) lv_timer_pause(s_anim_timer);
  if (s_hide_timer) {
    lv_timer_del(s_hide_timer);
    s_hide_timer = nullptr;
  }
}

bool chonk_popin_visible() {
  return s_wrap && !lv_obj_has_flag(s_wrap, LV_OBJ_FLAG_HIDDEN);
}
