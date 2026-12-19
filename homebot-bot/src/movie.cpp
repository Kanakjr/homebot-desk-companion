// Movie mode. See movie.h.
#include "movie.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <stdlib.h>
#include "cat.h"
#include "chonk_cat_stencils.h"
#include "face.h"
#include "fast_ring.h"
#include "pixel_ui.h"
#include "fonts/hb_fonts.h"

#ifdef ARDUINO
#include "companion.h"
#else
// Simulator: the sim provides these (logs them, and the live sim can forward them to a hub).
void companion_cmd(const char *a, float v = NAN);
void companion_ambience(const char *p);
#endif

#define C_PUMPKIN lv_color_hex(0xF2994A)
#define C_CYAN lv_color_hex(0x5FD4E6)
#define C_CARD lv_color_hex(0x17161A)
#define C_CARD_HI lv_color_hex(0x2A262C)
#define C_TRACK lv_color_hex(0x2A262C)
#define C_TEXT lv_color_hex(0xF5F2EE)
#define C_MUTED lv_color_hex(0x948C86)

#define CAT_DY (-4)
#define SLEEP_AFTER_MS 2500
#define SEEK_BACK 10
#define SEEK_FWD 30

enum RingMode { RING_PROGRESS, RING_VOLUME };

static lv_obj_t *root, *ring, *mv_chonk, *title_l, *info_l, *preview, *preview_l, *vol_l, *amb_l, *next_chip;
static lv_obj_t *skip_btn, *skip_l;
static int s_skip_seg = -1;        // segment the skip button is showing (-1 none)
static float s_skipped_start = -1; // a segment already skipped (or dismissed) doesn't come back
static uint8_t mv_chonk_step = 0;
static uint32_t mv_happy_until = 0;
static bool mv_sleeping = false;
static lv_obj_t *s_home;
static int s_home_dy;
static int s_root_index;
static void (*s_on_change)();

static NowPlaying s_np = {"idle"};
static uint32_t s_np_at;          // lv_tick when s_np.pos was true
static uint32_t s_paused_at;
static bool s_active, s_dismissed, s_dragging;
static int s_press_value;   // ring value when the finger went down
static bool s_drag_ok;      // the drag started on the knob
static RingMode s_mode = RING_PROGRESS;
static uint32_t s_mode_until, s_preview_until;

static const char *const AMB[] = {"movie", "pause", "bright", "off"};
static const char *const AMB_LABEL[] = {"MOVIE  \xC2\xB7  LIGHTS DIMMED", "MOVIE  \xC2\xB7  LIGHTS LOW",
                                        "MOVIE  \xC2\xB7  LIGHTS UP", "MOVIE  \xC2\xB7  LIGHTS OFF"};
static int s_amb;

static bool playing() { return !strcmp(s_np.state, "playing"); }
static bool paused() { return !strcmp(s_np.state, "paused"); }

static float pos_now() {
  float p = s_np.pos;
  if (playing()) p += (lv_tick_get() - s_np_at) / 1000.0f;
  if (s_np.dur > 0 && p > s_np.dur) p = s_np.dur;
  return p < 0 ? 0 : p;
}

static void set_pos(float p) {
  s_np.pos = p < 0 ? 0 : (s_np.dur > 0 && p > s_np.dur ? s_np.dur : p);
  s_np_at = lv_tick_get();
}

static void fmt_time(char *out, size_t n, float s) {
  int t = (int)(s + 0.5f);
  if (t >= 3600) snprintf(out, n, "%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
  else snprintf(out, n, "%d:%02d", t / 60, t % 60);
}

static void set_ring_mode(RingMode m) {
  s_mode = m;
  if (m == RING_VOLUME) {
    lv_arc_set_range(ring, 0, 100);
    lv_arc_set_value(ring, s_np.vol < 0 ? 100 : s_np.vol);
    lv_obj_set_style_arc_color(ring, C_CYAN, LV_PART_INDICATOR);
    s_mode_until = lv_tick_get() + 4000;
  } else {
    lv_arc_set_range(ring, 0, 1000);
    lv_obj_set_style_arc_color(ring, C_PUMPKIN, LV_PART_INDICATOR);
  }
}

static void show_preview(const char *text) {
  lv_label_set_text(preview_l, text);
  lv_obj_clear_flag(preview, LV_OBJ_FLAG_HIDDEN);
  s_preview_until = lv_tick_get() + 1200;
}

// The segment playing now, or -1. Credits count too: NEXT EPISODE on an episode, SKIP CREDITS on a film.
static int segment_now(float pos) {
  for (int i = 0; i < s_np.seg_n; i++) {
    const NowPlaying::Seg &g = s_np.seg[i];
    if (pos >= g.start && pos < g.end - 1.0f && g.start != s_skipped_start) return i;
  }
  return -1;
}

static void update_skip(float pos) {
  const int k = segment_now(pos);
  if (k == s_skip_seg) return;
  s_skip_seg = k;
  if (k < 0) {
    lv_obj_add_flag(skip_btn, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  const char *t = s_np.seg[k].type;
  lv_label_set_text(skip_l, !strcmp(t, "intro") ? "SKIP INTRO" : !strcmp(t, "recap") ? "SKIP RECAP"
                            : !strcmp(s_np.kind, "episode") ? "NEXT EPISODE" : "SKIP CREDITS");
  lv_obj_clear_flag(skip_btn, LV_OBJ_FLAG_HIDDEN);
}

static void do_skip() {
  if (s_skip_seg < 0) return;
  const NowPlaying::Seg g = s_np.seg[s_skip_seg];
  s_skipped_start = g.start;
  if (!strcmp(g.type, "credits") && !strcmp(s_np.kind, "episode")) {
    companion_cmd("next");
    show_preview("Next episode");
  } else {
    set_pos(g.end);
    companion_cmd("seek", g.end);
    show_preview(!strcmp(g.type, "intro") ? "Intro skipped" : !strcmp(g.type, "recap") ? "Recap skipped" : "Credits skipped");
  }
  update_skip(pos_now());
}

static void skip_cb(lv_event_t *) { do_skip(); }

static void render() {
  if (!s_active) return;
  const uint32_t now = lv_tick_get();
  const float pos = pos_now();
  if (s_mode == RING_VOLUME && !s_dragging && (int32_t)(now - s_mode_until) > 0) set_ring_mode(RING_PROGRESS);
  if (s_mode == RING_PROGRESS && !s_dragging)
    lv_arc_set_value(ring, s_np.dur > 0 ? (int)(pos / s_np.dur * 1000) : 0);
  if (!s_dragging && (int32_t)(now - s_preview_until) > 0) lv_obj_add_flag(preview, LV_OBJ_FLAG_HIDDEN);

  char left[16], info[64];
  if (s_np.dur > 0) {
    const float rem = s_np.dur - pos;
    fmt_time(left, sizeof left, rem);
    time_t t = time(nullptr);
    if (paused()) {
      snprintf(info, sizeof info, "Paused  \xC2\xB7  %s left", left);
    } else if (t > 1700000000) {  // NTP has set the clock
      t += (time_t)rem;
      struct tm tm;
      localtime_r(&t, &tm);
      snprintf(info, sizeof info, "%s left  \xC2\xB7  ends %02d:%02d", left, tm.tm_hour, tm.tm_min);
    } else {
      snprintf(info, sizeof info, "%s left", left);
    }
  } else {
    snprintf(info, sizeof info, "%s", paused() ? "Paused" : "Playing");
  }
  lv_label_set_text(info_l, info);

  const bool near_end = s_np.dur > 0 && s_np.dur - pos < 150;
  if (!strcmp(s_np.kind, "episode") && near_end) lv_obj_clear_flag(next_chip, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(next_chip, LV_OBJ_FLAG_HIDDEN);

  // Paused: Stepped Chonk Cat loafs asleep (after a moment, so a quick pause-play doesn't flicker).
  const bool want_sleep = paused() && now - s_paused_at > SLEEP_AFTER_MS;
  if (want_sleep != mv_sleeping) {
    mv_sleeping = want_sleep;
    if (mv_chonk) lv_obj_invalidate(mv_chonk);
  }
  mv_chonk_step++;
  if (mv_chonk) lv_obj_invalidate(mv_chonk);
  lv_label_set_text_fmt(vol_l, "%d", s_np.vol < 0 ? 100 : s_np.vol);
  update_skip(pos);
}

static void mv_chonk_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  const uint32_t now = lv_tick_get();
  ChonkFrameId fid;
  if (mv_sleeping) fid = CHONK_SLEEP_0;
  else if ((int32_t)(now - mv_happy_until) < 0) fid = (mv_chonk_step & 1) ? CHONK_HAPPY_0 : CHONK_HAPPY_1;
  else {
    static const ChonkFrameId SEQ[] = {CHONK_IDLE_0, CHONK_IDLE_0, CHONK_IDLE_1, CHONK_BLINK};
    fid = SEQ[mv_chonk_step % 4];
  }
  int16_t dy = mv_sleeping ? ((mv_chonk_step & 1) ? 2 : 0) : 0;
  chonk_draw_centered(ctx, fid, (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2 + dy, 14,
                      C_PUMPKIN, lv_color_hex(0xfde68a), false);
}

static void build_ui();

static void activate() {
  if (s_active) return;
  if (!root) build_ui();
  s_active = true;
  mv_sleeping = false;
  mv_happy_until = lv_tick_get() + 1400;
  lv_obj_clear_flag(root, LV_OBJ_FLAG_HIDDEN);
  set_ring_mode(RING_PROGRESS);
  if (s_on_change) s_on_change();
}

static void deactivate() {
  if (!s_active) return;
  s_active = false;
  lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);
  if (s_on_change) s_on_change();
}

// ---------- events ----------

static void centre_cb(lv_event_t *e) {
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_SHORT_CLICKED) {
    set_pos(pos_now());
    const bool to_pause = playing();
    strcpy(s_np.state, to_pause ? "paused" : "playing");
    if (to_pause) s_paused_at = lv_tick_get();
    companion_cmd(to_pause ? "pause" : "play");
    if (!to_pause) mv_happy_until = lv_tick_get() + 1200;
    render();
  } else if (code == LV_EVENT_LONG_PRESSED) {
    s_dismissed = true;  // back to the pages until playback changes
    deactivate();
  }
}

static void seek_cb(lv_event_t *e) {
  const int delta = (int)(intptr_t)lv_event_get_user_data(e);
  set_pos(pos_now() + delta);
  companion_cmd("seek_rel", (float)delta);
  char b[16];
  snprintf(b, sizeof b, "%+d s", delta);
  show_preview(b);
  render();
}

static void ring_cb(lv_event_t *e) {
  const lv_event_code_t code = lv_event_get_code(e);
  const int v = lv_arc_get_value(ring);
  char b[32];
  if (code == LV_EVENT_PRESSED) {
    s_press_value = v;
    s_drag_ok = false;
    return;
  }
  // (s_drag_ok also tells ui.cpp's gesture hook that this touch was a seek, not a swipe)
  if (code == LV_EVENT_VALUE_CHANGED) {
    // LVGL jumps the value to wherever the ring was touched. Only a drag that starts near the
    // knob counts, so brushing the bezel during a film can't jump an hour ahead.
    if (!s_drag_ok) {
      const int range = s_mode == RING_VOLUME ? 100 : 1000;
      if (abs(v - s_press_value) > range / 16) {
        lv_arc_set_value(ring, s_press_value);
        return;
      }
      s_drag_ok = true;
    }
    s_dragging = true;
    if (s_mode == RING_VOLUME) {
      snprintf(b, sizeof b, "Volume %d", v);
      s_mode_until = lv_tick_get() + 4000;
    } else {
      char t[16];
      fmt_time(t, sizeof t, v / 1000.0f * s_np.dur);
      snprintf(b, sizeof b, "Jump to %s", t);
    }
    show_preview(b);
  } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && s_dragging) {
    s_dragging = false;
    if (s_mode == RING_VOLUME) {
      s_np.vol = v;
      companion_cmd("vol", (float)v);
      s_mode_until = lv_tick_get() + 2500;
    } else if (s_np.dur > 0) {
      const float target = v / 1000.0f * s_np.dur;
      set_pos(target);
      companion_cmd("seek", target);
    }
    render();
  }
}

static void vol_cb(lv_event_t *) {
  set_ring_mode(s_mode == RING_VOLUME ? RING_PROGRESS : RING_VOLUME);
  show_preview(s_mode == RING_VOLUME ? "Drag the ring for volume" : "Progress");
  render();
}

static void amb_cb(lv_event_t *) {
  s_amb = (s_amb + 1) % 4;
  lv_label_set_text(amb_l, AMB_LABEL[s_amb]);
  companion_ambience(AMB[s_amb]);
}

static void next_cb(lv_event_t *) {
  companion_cmd("next");
  show_preview("Next episode");
}

static void timer_cb(lv_timer_t *) { render(); }

// ---------- build ----------

static lv_obj_t *blank(lv_obj_t *parent) {
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t col) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, col, 0);
  lv_label_set_text(l, text);
  return l;
}

static lv_obj_t *pill(lv_obj_t *parent, const char *icon, lv_color_t icol, const char *text, lv_obj_t **text_l,
                      int x, int y, lv_event_cb_t cb) {
  lv_obj_t *p = blank(parent);
  lv_obj_set_size(p, LV_SIZE_CONTENT, 36);
  lv_obj_set_style_pad_hor(p, 12, 0);
  lv_obj_set_style_pad_column(p, 4, 0);
  lv_obj_set_style_radius(p, 18, 0);
  lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(p, C_CARD, 0);
  lv_obj_set_style_bg_color(p, C_CARD_HI, LV_STATE_PRESSED);
  lv_obj_set_flex_flow(p, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(p, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_align(p, LV_ALIGN_CENTER, x, y);
  if (icon) label(p, icon, &hb_icons_24, icol);
  lv_obj_t *t = label(p, text, &hb_inter_16, C_TEXT);
  if (text_l) *text_l = t;
  lv_obj_add_event_cb(p, cb, LV_EVENT_CLICKED, nullptr);
  return p;
}

static lv_obj_t *round_btn(lv_obj_t *parent, int size, const char *icon, const lv_font_t *font, int x, int y) {
  lv_obj_t *b = blank(parent);
  lv_obj_set_size(b, size, size);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(b, C_CARD, 0);
  lv_obj_set_style_bg_color(b, C_CARD_HI, LV_STATE_PRESSED);
  lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_align(b, LV_ALIGN_CENTER, x, y);
  lv_obj_center(label(b, icon, font, C_TEXT));
  return b;
}

static lv_obj_t *s_scr;

// Pixel-Block LED draw callback for the Movie/Cinema seek & volume ring (keeps lv_arc touch/drag).
static void pixel_ring_draw_cb(lv_event_t *e) {
  lv_event_code_t code = lv_event_get_code(e);
  if (code != LV_EVENT_DRAW_MAIN) return;
  lv_obj_t *o = lv_event_get_target(e);
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  const lv_point_t c = {(lv_coord_t)((o->coords.x1 + o->coords.x2) / 2),
                        (lv_coord_t)((o->coords.y1 + o->coords.y2) / 2)};
  const int16_t r = (int16_t)((o->coords.x2 - o->coords.x1) / 2 - 6);
  const int range = s_mode == RING_VOLUME ? 100 : 1000;
  const int val = LV_CLAMP(0, lv_arc_get_value(o), range);
  const int16_t sweep = (int16_t)((360 * val) / range);
  const lv_color_t col = s_mode == RING_VOLUME ? C_CYAN : C_PUMPKIN;
  pixel_arc_draw(ctx, c, r, 10, 270, 630, C_TRACK, LV_OPA_COVER);
  if (sweep > 0) pixel_arc_draw(ctx, c, r, 10, 270, (int16_t)(270 + sweep), col, LV_OPA_COVER);
  const float rad = (float)(270 + sweep) * 0.01745329f;
  const int16_t kx = (int16_t)lroundf(c.x + r * cosf(rad));
  const int16_t ky = (int16_t)lroundf(c.y + r * sinf(rad));
  lv_draw_rect_dsc_t rd;
  lv_draw_rect_dsc_init(&rd);
  rd.bg_opa = LV_OPA_COVER;
  rd.radius = 0;
  rd.bg_color = C_TEXT;
  lv_area_t outer = {(lv_coord_t)(kx - 10), (lv_coord_t)(ky - 10), (lv_coord_t)(kx + 10), (lv_coord_t)(ky + 10)};
  lv_draw_rect(ctx, &rd, &outer);
  rd.bg_color = col;
  lv_area_t inner = {(lv_coord_t)(kx - 5), (lv_coord_t)(ky - 5), (lv_coord_t)(kx + 5), (lv_coord_t)(ky + 5)};
  lv_draw_rect(ctx, &rd, &inner);
}

static void pixel_ring_clear_cb(lv_event_t *e) {
  lv_obj_draw_part_dsc_t *d = lv_event_get_draw_part_dsc(e);
  if (d->part == LV_PART_MAIN || d->part == LV_PART_INDICATOR || d->part == LV_PART_KNOB) {
    d->rect_dsc = nullptr;
    if (d->arc_dsc) d->arc_dsc->opa = 0;
  }
}

// Built on first use: the widgets cost ~10 KB of internal RAM, which is tight with Wi-Fi up.
static void build_ui() {
  root = blank(s_scr);
  lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(root, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
  lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);  // nothing underneath gets touches

  // Progress: a full ring in Pumpkin orange. Drag it (from the knob) to seek.
  ring = lv_arc_create(root);
  lv_obj_set_size(ring, 432, 432);
  lv_obj_center(ring);
  lv_arc_set_rotation(ring, 270);
  lv_arc_set_bg_angles(ring, 0, 360);
  lv_arc_set_range(ring, 0, 1000);
  lv_obj_set_style_arc_width(ring, 12, LV_PART_MAIN);
  lv_obj_set_style_arc_width(ring, 12, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(ring, C_TRACK, LV_PART_MAIN);
  lv_obj_set_style_arc_color(ring, C_PUMPKIN, LV_PART_INDICATOR);
  lv_obj_set_style_arc_opa(ring, 0, LV_PART_MAIN);
  lv_obj_set_style_arc_opa(ring, 0, LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(ring, 0, LV_PART_KNOB);
  lv_obj_add_event_cb(ring, pixel_ring_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_add_event_cb(ring, pixel_ring_clear_cb, LV_EVENT_DRAW_PART_BEGIN, nullptr);
  lv_obj_add_flag(ring, LV_OBJ_FLAG_ADV_HITTEST);
  lv_obj_add_event_cb(ring, ring_cb, LV_EVENT_PRESSED, nullptr);
  lv_obj_add_event_cb(ring, ring_cb, LV_EVENT_VALUE_CHANGED, nullptr);
  lv_obj_add_event_cb(ring, ring_cb, LV_EVENT_RELEASED, nullptr);
  lv_obj_add_event_cb(ring, ring_cb, LV_EVENT_PRESS_LOST, nullptr);

  // Warm-amber Stepped Chonk Cat replaces v1 Pumpkin inside Movie/Cinema mode.
  mv_chonk = blank(root);
  lv_obj_set_size(mv_chonk, 184, 156);
  lv_obj_align(mv_chonk, LV_ALIGN_CENTER, 0, CAT_DY);
  lv_obj_clear_flag(mv_chonk, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(mv_chonk, mv_chonk_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);

  lv_obj_t *centre = blank(root);
  lv_obj_set_size(centre, 210, 210);
  lv_obj_set_style_radius(centre, LV_RADIUS_CIRCLE, 0);
  lv_obj_align(centre, LV_ALIGN_CENTER, 0, CAT_DY);
  lv_obj_add_flag(centre, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(centre, centre_cb, LV_EVENT_SHORT_CLICKED, nullptr);
  lv_obj_add_event_cb(centre, centre_cb, LV_EVENT_LONG_PRESSED, nullptr);

  // -10 / +30, left and right of Pumpkin.
  lv_obj_t *b = round_btn(root, 62, "-10", &hb_inter_20, -150, CAT_DY);
  lv_obj_add_event_cb(b, seek_cb, LV_EVENT_CLICKED, (void *)(intptr_t)-SEEK_BACK);
  b = round_btn(root, 62, "+30", &hb_inter_20, 150, CAT_DY);
  lv_obj_add_event_cb(b, seek_cb, LV_EVENT_CLICKED, (void *)(intptr_t)SEEK_FWD);

  // Caption: tap to cycle the room lights (Dim, Low, Up, Off) through the companion.
  lv_obj_t *cap = blank(root);
  lv_obj_set_size(cap, LV_SIZE_CONTENT, 30);
  lv_obj_set_style_pad_hor(cap, 10, 0);
  lv_obj_set_style_radius(cap, 15, 0);
  lv_obj_set_style_bg_color(cap, C_CARD_HI, LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(cap, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_add_flag(cap, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_align(cap, LV_ALIGN_CENTER, 0, -156);
  amb_l = label(cap, AMB_LABEL[0], &hb_inter_16, C_PUMPKIN);
  lv_obj_set_style_text_letter_space(amb_l, 1, 0);
  lv_obj_center(amb_l);
  lv_obj_add_event_cb(cap, amb_cb, LV_EVENT_CLICKED, nullptr);

  lv_obj_t *vp = pill(root, ICON_VOLUME, C_CYAN, "100", &vol_l, 0, -120, vol_cb);
  lv_obj_set_height(vp, 30);

  title_l = label(root, "", &hb_inter_20, C_TEXT);
  lv_obj_set_width(title_l, 290);
  lv_obj_set_style_text_align(title_l, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(title_l, LV_LABEL_LONG_DOT);
  lv_obj_align(title_l, LV_ALIGN_CENTER, 0, 130);
  info_l = label(root, "", &hb_inter_16, C_MUTED);
  lv_obj_set_width(info_l, 270);
  lv_obj_set_style_text_align(info_l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(info_l, LV_ALIGN_CENTER, 0, 158);

  // Skip intro / recap / credits: one big button over the cat while a marker is playing.
  // 240 x 96 px = 18.7 x 7.5 mm, the biggest target on the board: it's the one you reach for.
  skip_btn = blank(root);
  lv_obj_set_size(skip_btn, 240, 96);
  lv_obj_align(skip_btn, LV_ALIGN_CENTER, 0, CAT_DY);
  lv_obj_set_style_radius(skip_btn, 48, 0);
  lv_obj_set_style_bg_color(skip_btn, C_PUMPKIN, 0);
  lv_obj_set_style_bg_color(skip_btn, lv_color_hex(0xFFB878), LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(skip_btn, LV_OPA_COVER, 0);
  lv_obj_set_style_shadow_width(skip_btn, 0, 0);
  lv_obj_add_flag(skip_btn, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(skip_btn, skip_cb, LV_EVENT_CLICKED, nullptr);
  skip_l = label(skip_btn, "SKIP INTRO", &hb_inter_24, lv_color_hex(0x1A1208));
  lv_obj_set_style_text_letter_space(skip_l, 2, 0);
  lv_obj_center(skip_l);
  lv_obj_add_flag(skip_btn, LV_OBJ_FLAG_HIDDEN);

  next_chip = pill(root, ICON_NEXT, C_PUMPKIN, "Next episode", nullptr, 0, 92, next_cb);
  lv_obj_add_flag(next_chip, LV_OBJ_FLAG_HIDDEN);

  preview = blank(root);
  lv_obj_set_size(preview, LV_SIZE_CONTENT, 40);
  lv_obj_set_style_pad_hor(preview, 16, 0);
  lv_obj_set_style_radius(preview, 20, 0);
  lv_obj_set_style_bg_opa(preview, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(preview, lv_color_hex(0x221E22), 0);
  lv_obj_set_style_border_width(preview, 1, 0);
  lv_obj_set_style_border_color(preview, C_PUMPKIN, 0);
  lv_obj_align(preview, LV_ALIGN_CENTER, 0, 92);
  preview_l = label(preview, "", &hb_inter_20, C_TEXT);
  lv_obj_center(preview_l);
  lv_obj_add_flag(preview, LV_OBJ_FLAG_HIDDEN);

  lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);
  // Stay below the toast: right above the screens.
  lv_obj_move_to_index(root, s_root_index);
}

void movie_build(lv_obj_t *scr, lv_obj_t *home, int home_cat_dy) {
  s_scr = scr;
  s_home = home;
  s_home_dy = home_cat_dy;
  s_root_index = lv_obj_get_child_cnt(scr);
  lv_timer_create(timer_cb, 500, nullptr);
}

void movie_set_on_change(void (*fn)()) { s_on_change = fn; }

bool movie_active() { return s_active; }

#ifndef ARDUINO
lv_obj_t *movie_debug_root() { return root; }
#endif

void movie_on_link(bool connected) {
  if (!connected) {
    strcpy(s_np.state, "idle");
    deactivate();
  }
}

void movie_on_now_playing(const NowPlaying &np) {
  const bool new_title = strcmp(np.title, s_np.title) != 0;
  const bool new_state = strcmp(np.state, s_np.state) != 0;
  const bool was_paused = paused();
  s_np = np;
  s_np_at = lv_tick_get();
  if (!strcmp(np.state, "idle") || (!playing() && !paused())) {
    s_dismissed = false;
    deactivate();
    return;
  }
  if (new_title || new_state) s_dismissed = false;
  if (new_title) s_skipped_start = -1, s_skip_seg = -2;  // -2: re-evaluate on the next render
  if (paused() && !was_paused) {
    s_paused_at = lv_tick_get();
    if (s_active) cat_play("ear");
  } else if (playing() && was_paused && s_active) {
    cat_play("happy");
  }
  if (!s_dismissed) activate();
  if (!s_active) return;
  char t[96];
  if (!strcmp(np.kind, "episode") && np.sub[0]) snprintf(t, sizeof t, "%s  \xC2\xB7  %s", np.title, np.sub);
  else snprintf(t, sizeof t, "%s", np.title[0] ? np.title : "Now playing");
  lv_label_set_text(title_l, t);
  render();
}

void movie_on_tick(float pos, const char *state) {
  if (strcmp(state, s_np.state)) {
    NowPlaying np = s_np;
    strlcpy(np.state, state, sizeof np.state);
    np.pos = pos;
    movie_on_now_playing(np);
    return;
  }
  if (s_dragging) return;
  set_pos(pos);
  render();
}

// ---------- the Cinema app's gestures (ui.cpp routes swipes, the button and flicks here) ----------

bool movie_swipe(int dir) {
  if (!s_active) return false;
  switch (dir) {
    case MOVIE_LEFT:
      set_pos(pos_now() - SEEK_BACK);
      companion_cmd("seek_rel", (float)-SEEK_BACK);
      show_preview("-10 s");
      break;
    case MOVIE_RIGHT:
      set_pos(pos_now() + SEEK_FWD);
      companion_cmd("seek_rel", (float)SEEK_FWD);
      show_preview("+30 s");
      break;
    case MOVIE_UP:
      companion_cmd("subs");
      show_preview("Subtitles");
      break;
    case MOVIE_DOWN:
      set_ring_mode(s_mode == RING_VOLUME ? RING_PROGRESS : RING_VOLUME);
      show_preview(s_mode == RING_VOLUME ? "Volume: drag the ring" : "Progress");
      break;
  }
  render();
  return true;
}

bool movie_ring_took_touch() { return s_drag_ok; }
void movie_touch_down() { s_drag_ok = false; }  // a new touch: forget the last one's ring drag

bool movie_skip_visible() { return s_active && s_skip_seg >= 0; }

bool movie_skip() {
  if (!movie_skip_visible()) return false;
  do_skip();
  render();
  return true;
}

bool movie_resume() {
  if (s_active || !s_dismissed || (!playing() && !paused())) return false;
  s_dismissed = false;
  activate();
  render();
  return true;
}

void movie_dismiss() {
  if (!s_active) return;
  s_dismissed = true;  // back to the pages until playback changes
  deactivate();
}
