// HomeBot Bot round UI (v5): Pumpkin is the home screen.
//
//   HOME      Pumpkin, the clock at the top, and a "collar" of thin arcs on the rim that
//             light up for what's going on: lights (left), music (right), Mac health
//             (bottom), a new event (top).
//   swipes    from Home: right = Lights & air, left = Music, up = Mac rings, down = Clock.
//             On an overlay any swipe goes back to Pumpkin, and so does 12 s without a touch.
//             Tapping a collar arc opens its overlay too.
//   tap       pet Pumpkin.
//   hold      the scene wheel: slide to Movie, Chill, Focus, Sleep or All off, let go to run it
//             (let go in the middle to cancel).
//
// Gestures are read in one place: a wrapper around the touch driver's read callback sees every
// sample before LVGL does, so a swipe that starts on a button never turns into a click
// (lv_indev_wait_release), and Home needs no widgets of its own to catch taps and holds.
//
// Principles kept from v4:
//  - Every tap responds instantly (optimistic state). The command runs in the background; while
//    it is in flight, and for a short settle window after, polled state for that device is
//    ignored so it never flips back.
//  - Commands send explicit target states (on/off, brightness), never toggles.
//  - True black, Inter text, one accent per screen.
#include "ui.h"
#include "companion.h"
#include "ctx_types.h"
#include "chonk_popin.h"
#include "pixel_ui.h"
#include "watch_screens.h"
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <lvgl.h>
#include "board/lcd_bsp.h"
#include "board/imu.h"
#include "fonts/hb_fonts.h"
#include "cat.h"
#include "face.h"
#include "fast_ring.h"
#include "movie.h"

#ifdef ARDUINO
#include <Arduino.h>
#define UI_LOG(...) Serial.printf(__VA_ARGS__)
#else
#include <stdio.h>
#define UI_LOG(...) printf(__VA_ARGS__)
#endif

// ---------- design tokens ----------
#define C_BG       lv_color_hex(0x000000)
#define C_TRACK    lv_color_hex(0x2A262C)
#define C_CARD     lv_color_hex(0x17161A)
#define C_CARD_HI  lv_color_hex(0x2A262C)
#define C_TEXT     lv_color_hex(0xF5F2EE)
#define C_MUTED    lv_color_hex(0x948C86)
#define C_DIM      lv_color_hex(0x4A4448)
#define C_INK      lv_color_hex(0x141012)   // text on bright fills
#define C_AMBER    lv_color_hex(0xFFB547)   // lights
#define C_CYAN     lv_color_hex(0x5FD4E6)   // music
#define C_GREEN    lv_color_hex(0x7ED69A)   // Mac healthy
#define C_RED      lv_color_hex(0xFF5F5F)   // Mac hot, errors
#define C_PALE     lv_color_hex(0xFFF1C2)   // new event
#define C_ORANGE   lv_color_hex(0xF2994A)   // Pumpkin: scene wheel
#define C_AIR      lv_color_hex(0x5EEAD4)
#define C_CPU      lv_color_hex(0xFF9B6A)
#define C_RAM      lv_color_hex(0xFFD166)
#define C_DISK     lv_color_hex(0x7CC4FF)
#define C_TEMP     lv_color_hex(0xC3A6FF)

#define F_S   (&hb_inter_16)
#define F_M   (&hb_inter_20)
#define F_L   (&hb_inter_24)
#define F_XL  (&hb_inter_32)
#define F_NUM (&hb_clock_96)   // digits, ':' and '-' only
#define I_S   (&hb_icons_24)
#define I_M   (&hb_icons_32)
#define I_L   (&hb_icons_48)

#define SCR 466
#define CX 233
#define CY 233
#define CAT_DY 23                 // Pumpkin's 364 px box sits at x 51, y 74: a rim band stays free
#define SETTLE_MS 3000            // ignore polled state this long after a command succeeds
#define OVERLAY_RETURN_MS 12000   // an overlay goes back to Pumpkin after this long without a touch
// Overlays switch in one frame. A fade (style opacity over the whole screen) measured ~100 ms
// per frame on the board, i.e. 2-3 choppy frames, slower than just showing the screen (~50 ms).
#define OVERLAY_ANIM 0
#define SWIPE_PX 40
#define TAP_SLOP_PX 12
#define HOLD_MS 480               // press and hold Pumpkin this long for the scene wheel
#define DIAL_TOUCH_R 168          // on the dials, a touch this far out drags the ring
#define NIGHT_START 23
#define NIGHT_END 6
#define NIGHT_DIM_MS 60000        // at night, dim after this long without a touch
#define NIGHT_LEVEL 36
#define DEFAULT_BRIGHT 96         // comfortable AMOLED default before companion sync (~38%)
#define SYNC_MIN_BRIGHT 20        // floor when monitor brightness is 0%
#define SYNC_MAX_BRIGHT 185       // ceiling when monitor brightness is 100%
#define HERO_SHOW_MS 10000        // stats-up view auto-returns to avatar-first after 10 s idle
#define HERO_PERIOD_MS 45000      // unused in avatar-first mode (kept for compat)
#define HERO_SCALE_MIN 5
#define HERO_SCALE_MAX 20
#define MAC_HOT_CPU 92            // % CPU, held for MAC_HOT_SAMPLES samples (5 s apart)
#define MAC_HOT_SAMPLES 3

static volatile bool s_awake = true;
static lv_obj_t *home, *ov[UI_SCREEN_COUNT];
static int s_screen = UI_HOME;
static uint32_t s_last_touch;
static bool s_online;

static float dist(float dx, float dy) { return sqrtf(dx * dx + dy * dy); }
// Compass angle of a point around the screen centre: 0 = top, clockwise, degrees [0, 360).
static float compass(float dx, float dy) {
  float a = atan2f(dx, -dy) * 57.29578f;
  return a < 0 ? a + 360 : a;
}

static bool night_now() {
  time_t now = time(nullptr);
  if (now < 1700000000) return false;
  struct tm tm;
  localtime_r(&now, &tm);
  return tm.tm_hour >= NIGHT_START || tm.tm_hour < NIGHT_END;
}

// ---------- state: server snapshot + optimistic overrides ----------

struct Pending {
  char id[48];
  uint8_t inflight;   // commands sent, not yet answered
  uint32_t until;     // settle deadline after the last success
  bool on;
  int brightness;
  char mode[12];
};
static void md_apply_pending();
static HbSnapshot s_server;  // last state from HomeBot
static HbSnapshot s_view;    // what the UI shows (server + pending overrides)
static Pending s_pend[HB_MAX_ENTITIES];
static MacStats s_mac = {-1, -1, -1, -1};
static uint8_t s_mac_hot_n;  // consecutive hot samples

static bool pend_active(const Pending &p) {
  return p.id[0] && (p.inflight > 0 || (int32_t)(lv_tick_get() - p.until) < 0);
}

static Pending *pend_find(const char *id, bool create) {
  Pending *free_slot = nullptr;
  for (auto &p : s_pend) {
    if (p.id[0] && !strcmp(p.id, id)) return &p;
    if (!free_slot && !pend_active(p)) free_slot = &p;
  }
  if (!create || !free_slot) return nullptr;
  memset(free_slot, 0, sizeof *free_slot);
  strlcpy(free_slot->id, id, sizeof free_slot->id);
  free_slot->brightness = -1;
  return free_slot;
}

static HbEntity *view_entity(const char *id) {
  for (int i = 0; i < s_view.entity_count; i++)
    if (!strcmp(s_view.entities[i].id, id)) return &s_view.entities[i];
  return nullptr;
}

static void compose_view() {
  s_view = s_server;
  for (int i = 0; i < s_view.entity_count; i++) {
    HbEntity &e = s_view.entities[i];
    Pending *p = pend_find(e.id, false);
    if (!p || !pend_active(*p)) continue;
    e.on = p->on;
    if (p->brightness > 0) e.brightness = p->brightness;
    if (p->mode[0]) strlcpy(e.mode, p->mode, sizeof e.mode);
  }
  md_apply_pending();
}

static void render_all();

static void command_power(HbEntity &e, bool on) {
  Pending *p = pend_find(e.id, true);
  if (p) {
    p->inflight++;
    p->on = on;
    if (e.brightness > 0) p->brightness = e.brightness;
    strlcpy(p->mode, e.mode, sizeof p->mode);
  }
  e.on = on;
  hb_set_power(e, on);
  render_all();
}

static void command_brightness(HbEntity &e, int value) {
  Pending *p = pend_find(e.id, true);
  if (p) {
    p->inflight++;
    p->on = value > 0;
    p->brightness = value > 0 ? value : e.brightness;
  }
  e.on = value > 0;
  if (value > 0) e.brightness = value;
  hb_set_light(e.id, value);
  render_all();
}

static void command_mode(HbEntity &e, const char *mode) {
  Pending *p = pend_find(e.id, true);
  if (p) {
    p->inflight++;
    p->on = true;
    strlcpy(p->mode, mode, sizeof p->mode);
  }
  e.on = true;
  strlcpy(e.mode, mode, sizeof e.mode);
  hb_set_fan_mode(e.id, mode);
  render_all();
}

// ---------- shared widgets ----------

static lv_style_t st_pressable;
static lv_style_transition_dsc_t tr_fast;

static lv_obj_t *mk_label(lv_obj_t *parent, const char *txt, const lv_font_t *font, lv_color_t color) {
  lv_obj_t *l = lv_label_create(parent);
  lv_label_set_text(l, txt);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  return l;
}

static lv_obj_t *mk_blank(lv_obj_t *parent) {
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

static lv_obj_t *mk_row(lv_obj_t *parent, int gap) {
  lv_obj_t *r = mk_blank(parent);
  lv_obj_set_size(r, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(r, gap, 0);
  lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICKABLE);
  return r;
}

// Rounded pill: optional icon + text. Clickable when cb is given.
static lv_obj_t *mk_chip(lv_obj_t *parent, const char *icon, lv_color_t icol, const char *text, lv_obj_t **text_out,
                         lv_event_cb_t cb, void *ud) {
  lv_obj_t *c = mk_blank(parent);
  lv_obj_set_size(c, LV_SIZE_CONTENT, 34);
  lv_obj_set_style_pad_hor(c, 12, 0);
  lv_obj_set_style_pad_column(c, 6, 0);
  lv_obj_set_style_radius(c, 17, 0);
  lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(c, C_CARD, 0);
  lv_obj_set_style_border_width(c, 1, 0);
  lv_obj_set_style_border_color(c, C_TRACK, 0);
  lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  if (icon) mk_label(c, icon, I_S, icol);
  lv_obj_t *t = mk_label(c, text, F_S, C_TEXT);
  if (text_out) *text_out = t;
  if (cb) {
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(c, 6);
    lv_obj_set_style_bg_color(c, C_CARD_HI, LV_STATE_PRESSED);
    lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, ud);
  } else {
    lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICKABLE);
  }
  return c;
}

static lv_obj_t *mk_round_btn(lv_obj_t *t, int size, lv_color_t bg, const char *icon, const lv_font_t *font,
                              lv_color_t fg, int x, int y, lv_event_cb_t cb) {
  lv_obj_t *b = mk_blank(t);
  lv_obj_set_size(b, size, size);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(b, bg, 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_add_style(b, &st_pressable, LV_STATE_PRESSED);
  lv_obj_set_style_transition(b, &tr_fast, 0);
  lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_align(b, LV_ALIGN_CENTER, x, y);
  lv_obj_center(mk_label(b, icon, font, fg));
  if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
  return b;
}

// Big number in the digits font with a smaller unit next to it ("72" "%").
struct BigNum { lv_obj_t *row, *num, *unit; };
static BigNum mk_bignum(lv_obj_t *parent, lv_color_t col, int y) {
  BigNum b;
  b.row = mk_row(parent, 2);
  lv_obj_set_flex_align(b.row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lv_obj_align(b.row, LV_ALIGN_CENTER, 0, y);
  b.num = mk_label(b.row, "--", F_NUM, col);
  b.unit = mk_label(b.row, "%", F_XL, C_MUTED);
  lv_obj_set_style_pad_bottom(b.unit, 14, 0);
  return b;
}
static void bignum_set(BigNum &b, int v, const char *unit, lv_color_t col) {
  if (v < 0) lv_label_set_text(b.num, "--");
  else lv_label_set_text_fmt(b.num, "%d", v);
  lv_label_set_text(b.unit, unit);
  lv_obj_set_style_text_color(b.num, col, 0);
  lv_obj_set_style_text_font(b.unit, F_XL, 0);
  lv_obj_clear_flag(b.num, LV_OBJ_FLAG_HIDDEN);
}
// A word instead of a number ("Off", "Cool").
static void bignum_word(BigNum &b, const char *word, lv_color_t col) {
  lv_obj_add_flag(b.num, LV_OBJ_FLAG_HIDDEN);
  lv_label_set_text(b.unit, word);
  lv_obj_set_style_text_font(b.unit, F_XL, 0);
  lv_obj_set_style_text_color(b.unit, col, 0);
}

static void init_styles() {
  static const lv_style_prop_t props[] = {LV_STYLE_BG_COLOR, LV_STYLE_TRANSFORM_WIDTH, LV_STYLE_TRANSFORM_HEIGHT,
                                          LV_STYLE_PROP_INV};
  lv_style_transition_dsc_init(&tr_fast, props, lv_anim_path_ease_out, 160, 0, nullptr);
  lv_style_init(&st_pressable);
  lv_style_set_transform_width(&st_pressable, -4);
  lv_style_set_transform_height(&st_pressable, -4);
}

// Area of a ring between two LVGL angles (degrees), radii r0..r1 around the obj's centre.
static void invalidate_arc(lv_obj_t *obj, float a0, float a1, float r0, float r1) {
  if (a1 < a0) { float t = a0; a0 = a1; a1 = t; }
  const float cx = obj->coords.x1 + CX, cy = obj->coords.y1 + CY;
  float x1 = 1e9f, y1 = 1e9f, x2 = -1e9f, y2 = -1e9f;
  for (float a = a0;; a += 4) {
    if (a > a1) a = a1;
    const float c = cosf(a * 0.0174533f), s = sinf(a * 0.0174533f);
    for (float r : {r0, r1}) {
      const float x = cx + r * c, y = cy + r * s;
      x1 = fminf(x1, x), y1 = fminf(y1, y), x2 = fmaxf(x2, x), y2 = fmaxf(y2, y);
    }
    if (a >= a1) break;
  }
  lv_area_t ar = {(lv_coord_t)floorf(x1 - 2), (lv_coord_t)floorf(y1 - 2), (lv_coord_t)ceilf(x2 + 2),
                  (lv_coord_t)ceilf(y2 + 2)};
  lv_obj_invalidate_area(obj, &ar);
}

// ---------- toast ----------

static lv_obj_t *toast, *toast_icon, *toast_text;
static lv_timer_t *toast_timer;

static void opa_anim_cb(void *o, int32_t v) { lv_obj_set_style_opa((lv_obj_t *)o, (lv_opa_t)v, 0); }
static void toast_hidden_cb(lv_anim_t *a) { lv_obj_add_flag((lv_obj_t *)a->var, LV_OBJ_FLAG_HIDDEN); }

static void toast_hide_cb(lv_timer_t *t) {
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, toast);
  lv_anim_set_exec_cb(&a, opa_anim_cb);
  lv_anim_set_values(&a, 255, 0);
  lv_anim_set_time(&a, 180);
  lv_anim_set_ready_cb(&a, toast_hidden_cb);
  lv_anim_start(&a);
  lv_timer_del(t);
  toast_timer = nullptr;
}

static void show_toast(const char *text, bool ok, const char *icon = nullptr) {
  lv_label_set_text(toast_icon, icon ? icon : ok ? ICON_CHECK : ICON_ERROR);
  lv_obj_set_style_text_color(toast_icon, ok ? (icon ? C_ORANGE : C_GREEN) : C_RED, 0);
  lv_label_set_text(toast_text, text);
  lv_anim_del(toast, opa_anim_cb);
  lv_obj_clear_flag(toast, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_style_opa(toast, LV_OPA_COVER, 0);
  if (toast_timer) lv_timer_reset(toast_timer);
  else toast_timer = lv_timer_create(toast_hide_cb, 2400, nullptr);
}

static void build_toast() {
  toast = mk_blank(lv_layer_top());
  lv_obj_set_size(toast, LV_SIZE_CONTENT, 40);
  lv_obj_set_style_bg_color(toast, lv_color_hex(0x221E22), 0);
  lv_obj_set_style_bg_opa(toast, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(toast, 1, 0);
  lv_obj_set_style_border_color(toast, lv_color_hex(0x3A3236), 0);
  lv_obj_set_style_radius(toast, 20, 0);
  lv_obj_set_style_pad_hor(toast, 14, 0);
  lv_obj_set_style_pad_column(toast, 8, 0);
  lv_obj_set_flex_flow(toast, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(toast, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_align(toast, LV_ALIGN_BOTTOM_MID, 0, -40);
  toast_icon = mk_label(toast, ICON_CHECK, I_S, C_GREEN);
  toast_text = mk_label(toast, "", F_S, C_TEXT);
  lv_obj_set_style_max_width(toast_text, 230, 0);
  lv_label_set_long_mode(toast_text, LV_LABEL_LONG_DOT);
  lv_obj_add_flag(toast, LV_OBJ_FLAG_HIDDEN);
}

// ---------- helpers on the snapshot ----------

static int pct_of(const HbEntity &e) {
  if (!e.on) return 0;
  if (e.brightness < 0) return 100;
  return LV_CLAMP(1, (e.brightness * 100 + e.bmax / 2) / e.bmax, 100);
}

static int light_count() {
  int n = 0;
  for (int i = 0; i < s_view.entity_count; i++) n += s_view.entities[i].kind == EntityKind::Light;
  return n;
}

static HbEntity *light_at(int idx) {
  for (int i = 0; i < s_view.entity_count; i++)
    if (s_view.entities[i].kind == EntityKind::Light && idx-- == 0) return &s_view.entities[i];
  return nullptr;
}

static HbEntity *purifier() {
  for (int i = 0; i < s_view.entity_count; i++)
    if (s_view.entities[i].kind == EntityKind::Fan) return &s_view.entities[i];
  return nullptr;
}

static bool printer_active() {
  const char *st = s_view.printer_status;
  bool idle = !st[0] || !strcasecmp(st, "off") || !strcasecmp(st, "idle") || !strcasecmp(st, "offline") ||
              !strcasecmp(st, "finish");
  return !idle && s_view.printer_progress > 0 && s_view.printer_progress < 100;
}

static const HbMedia *playing_media() {
  for (int i = 0; i < s_view.media_count; i++)
    if (!strcmp(s_view.media[i].state, "playing")) return &s_view.media[i];
  return nullptr;
}

static void fmt_minutes(char *buf, size_t n, int mins) {
  if (mins >= 60) snprintf(buf, n, "%dh %02dm", mins / 60, mins % 60);
  else snprintf(buf, n, "%d min", mins);
}

static bool mac_known() { return s_mac.cpu >= 0 || s_mac.ram >= 0 || s_mac.disk >= 0; }
static bool mac_hot() { return s_mac.therm >= 2 || s_mac_hot_n >= MAC_HOT_SAMPLES; }

// Latest home event for the Clock screen and the top collar arc.
static char s_event[48] = "";
static time_t s_event_at;
static bool s_event_new;

// ======================================================================
// Home: Pumpkin + clock + collar
// ======================================================================

static lv_obj_t *home_time, *collar;

struct Collar {
  bool lights;
  int lights_pct;
  bool media;
  int mac;      // 0 unknown, 1 healthy, 2 hot
  bool event;
  bool operator!=(const Collar &o) const { return memcmp(this, &o, sizeof *this) != 0; }
};
static Collar s_col;

#define COL_R 225   // outer edge; centreline r 222
#define COL_W 6
#define GLOW_R 230
#define GLOW_W 16
#define COL_SPAN 76

static void collar_seg(lv_draw_ctx_t *ctx, lv_point_t c, int a0, int a1, bool live, lv_color_t col, lv_opa_t opa) {
  if (live) fast_ring_draw(ctx, c, GLOW_R, GLOW_W, a0, a1, lv_color_mix(col, C_BG, 46), opa, true);
  fast_ring_draw(ctx, c, COL_R, COL_W, a0, a1, live ? col : C_TRACK, opa, true);
}

static void collar_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  const lv_point_t c = {(lv_coord_t)(o->coords.x1 + CX), (lv_coord_t)(o->coords.y1 + CY)};
  const lv_opa_t opa = lv_obj_get_style_opa_recursive(o, LV_PART_MAIN);
  const int h = COL_SPAN / 2;
  // Left (lights): the lit part grows from the middle with the average brightness.
  collar_seg(ctx, c, 180 - h, 180 + h, false, C_TRACK, opa);
  if (s_col.lights) {
    const int lh = LV_MAX(6, COL_SPAN * s_col.lights_pct / 200);
    collar_seg(ctx, c, 180 - lh, 180 + lh, true, C_AMBER, opa);
  }
  collar_seg(ctx, c, -h, h, s_col.media, C_CYAN, opa);                         // right: music
  collar_seg(ctx, c, 90 - h, 90 + h, s_col.mac != 0, s_col.mac == 2 ? C_RED : C_GREEN, opa);  // bottom: Mac
  collar_seg(ctx, c, 270 - 20, 270 - 9, s_col.event, C_PALE, opa);             // top, split around the clock
  collar_seg(ctx, c, 270 + 9, 270 + 20, s_col.event, C_PALE, opa);
}

static void render_collar() {
  Collar n = {};
  int on = 0, sum = 0;
  for (int i = 0; i < s_view.entity_count; i++) {
    const HbEntity &e = s_view.entities[i];
    if (e.kind != EntityKind::Light || !e.on) continue;
    on++;
    sum += pct_of(e);
  }
  n.lights = on > 0;
  n.lights_pct = on ? sum / on : 0;
  n.media = playing_media() != nullptr;
  n.mac = !mac_known() ? 0 : mac_hot() ? 2 : 1;
  n.event = s_event_new;
  if (n != s_col) {
    s_col = n;
    lv_obj_invalidate(collar);
  }
}

static void build_home(lv_obj_t *scr) {
  home = mk_blank(scr);
  lv_obj_set_size(home, SCR, SCR);
  face_build(home, CAT_DY);
  lv_obj_add_flag(face_obj(), LV_OBJ_FLAG_PRESS_LOCK);

  // Above the cat: its sprite paints its whole box, black corners included.
  collar = mk_blank(home);
  lv_obj_set_size(collar, SCR, SCR);
  lv_obj_clear_flag(collar, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(collar, collar_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);

  home_time = mk_label(home, "--:--", F_S, C_MUTED);
  lv_obj_align(home_time, LV_ALIGN_TOP_MID, 0, 6);
}

// ======================================================================
// Dials (Lights, Music): a 300 degree ring, drag it for the value
// ======================================================================

#define DIAL_R 217        // outer edge; centreline r 205
#define DIAL_W 24
#define DIAL_A0 120       // LVGL degrees (compass 210, bottom left), clockwise ...
#define DIAL_SPAN 300     // ... to compass 150 (bottom right)
#define KNOB_R 14

struct Dial {
  lv_obj_t *obj;
  lv_color_t accent;
  int value;        // 0..100
  bool lit;         // accent, or dimmed when the device is off
  bool dragging;
  void (*on_change)(int v, bool done);
};

static float dial_angle(int v) { return DIAL_A0 + DIAL_SPAN * v / 100.0f; }

static void dial_invalidate(Dial &d, int v0, int v1) {
  invalidate_arc(d.obj, dial_angle(LV_MIN(v0, v1)) - 6, dial_angle(LV_MAX(v0, v1)) + 6, DIAL_R - DIAL_W - 4,
                 DIAL_R + 4);
}

static void dial_set(Dial &d, int v, bool lit) {
  v = LV_CLAMP(0, v, 100);
  if (v == d.value && lit == d.lit) return;
  if (lit != d.lit) dial_invalidate(d, 0, 100);
  else dial_invalidate(d, d.value, v);
  d.value = v;
  d.lit = lit;
}

static void dial_draw_cb(lv_event_t *e) {
  Dial &d = *(Dial *)lv_event_get_user_data(e);
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  const lv_point_t c = {(lv_coord_t)(d.obj->coords.x1 + CX), (lv_coord_t)(d.obj->coords.y1 + CY)};
  const lv_opa_t opa = lv_obj_get_style_opa_recursive(d.obj, LV_PART_MAIN);
  // Pixel-Block LED volume/progress ring matching all UI v2 screens
  pixel_arc_draw(ctx, c, DIAL_R - 4, 11, DIAL_A0, DIAL_A0 + DIAL_SPAN, lv_color_hex(0x22242c), opa);
  const lv_color_t col = d.lit ? d.accent : C_DIM;
  const float a = dial_angle(d.value);
  if (d.value > 0) pixel_arc_draw(ctx, c, DIAL_R - 4, 11, DIAL_A0, (int16_t)lroundf(a), col, opa);
  const float mid = DIAL_R - 4, k = 0.0174533f;
  const int16_t kx = (int16_t)lroundf(c.x + mid * cosf(a * k));
  const int16_t ky = (int16_t)lroundf(c.y + mid * sinf(a * k));
  lv_draw_rect_dsc_t rd;
  lv_draw_rect_dsc_init(&rd);
  rd.bg_opa = opa;
  rd.bg_color = C_TEXT;
  rd.radius = 0;
  lv_area_t outer = {(lv_coord_t)(kx - 10), (lv_coord_t)(ky - 10), (lv_coord_t)(kx + 10), (lv_coord_t)(ky + 10)};
  lv_draw_rect(ctx, &rd, &outer);
  rd.bg_color = col;
  lv_area_t inner = {(lv_coord_t)(kx - 5), (lv_coord_t)(ky - 5), (lv_coord_t)(kx + 5), (lv_coord_t)(ky + 5)};
  lv_draw_rect(ctx, &rd, &inner);
}

// A drag only starts on the ring near the knob, so a swipe from the bezel (or brushing the
// ring) never jumps the value: the touch then becomes a swipe back to Pumpkin instead.
#define DIAL_GRAB_DEG 30
static bool dial_grab(const Dial &d, float dx, float dy) {
  if (dist(dx, dy) < DIAL_TOUCH_R) return false;
  float diff = fabsf(compass(dx, dy) - (210 + DIAL_SPAN * d.value / 100.0f));
  while (diff > 360) diff -= 360;
  if (diff > 180) diff = 360 - diff;
  return diff <= DIAL_GRAB_DEG;
}

static void dial_touch(Dial &d, bool first) {
  lv_indev_t *in = lv_indev_get_act();
  if (!in) return;
  lv_point_t p;
  lv_indev_get_point(in, &p);
  const float dx = p.x - (d.obj->coords.x1 + CX), dy = p.y - (d.obj->coords.y1 + CY);
  if (first) d.dragging = dial_grab(d, dx, dy);
  if (!d.dragging) return;
  float rel = compass(dx, dy) - 210;
  if (rel < 0) rel += 360;
  int v = rel <= DIAL_SPAN ? (int)lroundf(rel * 100 / DIAL_SPAN) : (d.value > 50 ? 100 : 0);  // in the gap: stick to the nearer end
  if (v == d.value) return;
  dial_set(d, v, v > 0);
  if (d.on_change) d.on_change(v, false);
}

static void dial_event_cb(lv_event_t *e) {
  Dial &d = *(Dial *)lv_event_get_user_data(e);
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_PRESSED) dial_touch(d, true);
  else if (code == LV_EVENT_PRESSING) dial_touch(d, false);
  else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && d.dragging) {
    d.dragging = false;
    if (d.on_change) d.on_change(d.value, true);
  }
}

static void dial_build(Dial &d, lv_obj_t *parent, lv_color_t accent, void (*on_change)(int, bool)) {
  d.accent = accent;
  d.on_change = on_change;
  d.obj = mk_blank(parent);
  lv_obj_set_size(d.obj, SCR, SCR);
  lv_obj_add_flag(d.obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
  lv_obj_add_event_cb(d.obj, dial_draw_cb, LV_EVENT_DRAW_MAIN, &d);
  lv_obj_add_event_cb(d.obj, dial_event_cb, LV_EVENT_ALL, &d);
}

static lv_obj_t *mk_overlay(lv_obj_t *scr) {
  lv_obj_t *o = mk_blank(scr);
  lv_obj_set_size(o, SCR, SCR);
  lv_obj_set_style_bg_color(o, C_BG, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  return o;
}

// ======================================================================
// Lights & air
// ======================================================================

static Dial lt_dial;
static lv_obj_t *lt_chips, *lt_bulb, *lt_bulb_icon, *lt_air, *lt_air_text, *lt_hint;
static BigNum lt_num;
static char lt_sel[48] = "";
static char lt_chip_ids[HB_MAX_ENTITIES][48];
static int lt_chip_count = -1;

static HbEntity *current_light() {
  for (int i = 0; i < s_view.entity_count; i++)
    if (s_view.entities[i].kind == EntityKind::Light && !strcmp(s_view.entities[i].id, lt_sel))
      return &s_view.entities[i];
  HbEntity *first = light_at(0);
  if (first) strlcpy(lt_sel, first->id, sizeof lt_sel);
  return first;
}

static void lt_show_value(int pct, bool on) {
  if (on) bignum_set(lt_num, pct, "%", C_TEXT);
  else bignum_word(lt_num, "Off", C_MUTED);
  lv_obj_set_style_bg_color(lt_bulb, on ? C_AMBER : C_CARD, 0);
  lv_obj_set_style_text_color(lt_bulb_icon, on ? C_INK : C_MUTED, 0);
}

static void render_lights();

static void lt_chip_cb(lv_event_t *e) {
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  if (i < lt_chip_count) strlcpy(lt_sel, lt_chip_ids[i], sizeof lt_sel);
  render_lights();
}

static void lt_rebuild_chips() {
  lv_obj_clean(lt_chips);
  lt_chip_count = 0;
  for (int i = 0; i < s_view.entity_count && lt_chip_count < 4; i++) {
    const HbEntity &e = s_view.entities[i];
    if (e.kind != EntityKind::Light) continue;
    strlcpy(lt_chip_ids[lt_chip_count], e.id, sizeof lt_chip_ids[0]);
    lv_obj_t *t;
    lv_obj_t *c = mk_chip(lt_chips, nullptr, C_AMBER, e.name, &t, lt_chip_cb, (void *)(intptr_t)lt_chip_count);
    lv_obj_set_style_max_width(t, 104, 0);
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    (void)c;
    lt_chip_count++;
  }
}

static bool lt_chips_changed() {
  int n = 0;
  for (int i = 0; i < s_view.entity_count; i++) {
    const HbEntity &e = s_view.entities[i];
    if (e.kind != EntityKind::Light) continue;
    if (n >= 4) break;
    if (n >= lt_chip_count || strcmp(lt_chip_ids[n], e.id)) return true;
    n++;
  }
  return n != lt_chip_count;
}

static void render_lights() {
  if (lt_chips_changed()) lt_rebuild_chips();
  HbEntity *l = current_light();
  for (int i = 0; i < lt_chip_count; i++) {
    lv_obj_t *c = lv_obj_get_child(lt_chips, i);
    const bool sel = l && !strcmp(lt_chip_ids[i], l->id);
    lv_obj_set_style_bg_color(c, sel ? C_AMBER : C_CARD, 0);
    lv_obj_set_style_border_width(c, sel ? 0 : 1, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(c, 0), sel ? C_INK : C_TEXT, 0);
  }
  if (!l) {
    bignum_word(lt_num, "No lights", C_MUTED);
    dial_set(lt_dial, 0, false);
  } else if (!lt_dial.dragging) {
    const int pct = pct_of(*l);
    dial_set(lt_dial, pct, l->on);
    lt_show_value(pct, l->on);
  }
  HbEntity *f = purifier();
  if (!f) {
    lv_obj_add_flag(lt_air, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_clear_flag(lt_air, LV_OBJ_FLAG_HIDDEN);
    char mode[12], pm[12] = "";
    strlcpy(mode, f->mode[0] ? f->mode : "auto", sizeof mode);
    mode[0] = toupper(mode[0]);
    if (s_view.pm25 >= 0) snprintf(pm, sizeof pm, " %d", s_view.pm25);
    lv_label_set_text_fmt(lt_air_text, "Air%s \xC2\xB7 %s", pm, f->on ? mode : "Off");
  }
}

static void lt_dial_cb(int v, bool done) {
  lt_show_value(v, v > 0);
  if (!done) return;
  HbEntity *l = current_light();
  if (!l) return;
  command_brightness(*l, v == 0 ? 0 : LV_MAX(1, (v * l->bmax + 50) / 100));
}

static void lt_bulb_cb(lv_event_t *) {
  HbEntity *l = current_light();
  if (l) command_power(*l, !l->on);
}

static const char *FAN_MODES[] = {"auto", "silent", "favorite"};

static void lt_air_cb(lv_event_t *) {
  HbEntity *f = purifier();
  if (!f) return;
  int next = 0;
  if (f->on)
    for (int m = 0; m < 3; m++)
      if (!strcmp(f->mode, FAN_MODES[m])) next = (m + 1) % 3;
  command_mode(*f, FAN_MODES[next]);
}

static void build_lights(lv_obj_t *t) {
  dial_build(lt_dial, t, C_AMBER, lt_dial_cb);
  lt_chips = mk_row(t, 8);
  lv_obj_align(lt_chips, LV_ALIGN_CENTER, 0, -108);
  lt_num = mk_bignum(t, C_TEXT, -32);
  lt_bulb = mk_round_btn(t, 64, C_CARD, ICON_LIGHTBULB, I_M, C_MUTED, 0, 58, lt_bulb_cb);
  lt_bulb_icon = lv_obj_get_child(lt_bulb, 0);
  lt_air = mk_chip(t, ICON_AIR, C_AIR, "Air", &lt_air_text, lt_air_cb, nullptr);
  lv_obj_align(lt_air, LV_ALIGN_CENTER, 0, 124);
  lt_hint = mk_label(t, "LIGHTS", F_S, C_AMBER);
  lv_obj_set_style_text_letter_space(lt_hint, 2, 0);
  lv_obj_align(lt_hint, LV_ALIGN_CENTER, 0, 176);
}

// ======================================================================
// Music: same dial in cyan for the volume
// ======================================================================

static Dial md_dial;
static lv_obj_t *md_src, *md_title, *md_artist, *md_play_icon, *md_vol;
static char md_sel[48] = "";
static struct { char id[48]; char state[12]; float volume; uint32_t until; } md_pend;

static HbMedia *media_sel() {
  if (!s_view.media_count) return nullptr;
  for (int i = 0; i < s_view.media_count; i++)
    if (!strcmp(s_view.media[i].id, md_sel)) return &s_view.media[i];
  int pick = 0;  // whatever is playing, else Spotify, else the first player
  for (int i = 0; i < s_view.media_count; i++) {
    if (!strcmp(s_view.media[i].state, "playing")) { pick = i; break; }
    if (strstr(s_view.media[i].id, "spotify")) pick = i;
  }
  strlcpy(md_sel, s_view.media[pick].id, sizeof md_sel);
  return &s_view.media[pick];
}

static void md_apply_pending() {
  if (!md_pend.id[0] || (int32_t)(lv_tick_get() - md_pend.until) >= 0) return;
  for (int i = 0; i < s_view.media_count; i++) {
    HbMedia &m = s_view.media[i];
    if (strcmp(m.id, md_pend.id)) continue;
    if (md_pend.state[0]) strlcpy(m.state, md_pend.state, sizeof m.state);
    if (!isnan(md_pend.volume)) m.volume = md_pend.volume;
  }
}

static void render_music() {
  HbMedia *m = media_sel();
  if (!m) {
    lv_label_set_text(md_src, "No players");
    lv_label_set_text(md_title, "Nothing to play");
    lv_label_set_text(md_artist, "");
    dial_set(md_dial, 0, false);
    return;
  }
  const bool playing = !strcmp(m->state, "playing");
  lv_label_set_text(md_src, m->name);
  lv_label_set_text(md_title, m->title[0] ? m->title : (playing ? "Playing" : "Not playing"));
  lv_label_set_text(md_artist, m->artist);
  lv_label_set_text(md_play_icon, playing ? ICON_PAUSE : ICON_PLAY);
  if (!md_dial.dragging) {
    const int v = isnan(m->volume) ? 0 : (int)(m->volume * 100 + 0.5f);
    dial_set(md_dial, v, true);
    lv_label_set_text_fmt(md_vol, "Volume %d%%", v);
  }
}

static void md_pend_set(const HbMedia &m, const char *state, float vol) {
  strlcpy(md_pend.id, m.id, sizeof md_pend.id);
  strlcpy(md_pend.state, state ? state : "", sizeof md_pend.state);
  md_pend.volume = vol;
  md_pend.until = lv_tick_get() + 4000;
  md_apply_pending();
  render_music();
  render_collar();
}

static void md_play_cb(lv_event_t *) {
  HbMedia *m = media_sel();
  if (!m) return;
  const bool playing = !strcmp(m->state, "playing");
  hb_media(m->id, playing ? "pause" : "play");
  md_pend_set(*m, playing ? "paused" : "playing", NAN);
}

static void md_skip_cb(lv_event_t *e) {
  HbMedia *m = media_sel();
  if (!m) return;
  const bool next = (intptr_t)lv_event_get_user_data(e) > 0;
  hb_media(m->id, next ? "next" : "previous");
  show_toast(next ? "Next track" : "Previous track", true, next ? ICON_NEXT : ICON_PREV);
}

static void md_src_cb(lv_event_t *) {
  if (s_view.media_count < 2) return;
  int cur = 0;
  for (int i = 0; i < s_view.media_count; i++)
    if (!strcmp(s_view.media[i].id, md_sel)) cur = i;
  strlcpy(md_sel, s_view.media[(cur + 1) % s_view.media_count].id, sizeof md_sel);
  render_music();
}

static void md_dial_cb(int v, bool done) {
  lv_label_set_text_fmt(md_vol, "Volume %d%%", v);
  if (!done) return;
  HbMedia *m = media_sel();
  if (!m) return;
  hb_media(m->id, "volume_set", v / 100.0f);
  md_pend_set(*m, nullptr, v / 100.0f);
}

static void build_music(lv_obj_t *t) {
  dial_build(md_dial, t, C_CYAN, md_dial_cb);
  lv_obj_t *src = mk_chip(t, ICON_SPEAKER, C_CYAN, "", &md_src, md_src_cb, nullptr);
  lv_obj_set_style_max_width(md_src, 150, 0);
  lv_label_set_long_mode(md_src, LV_LABEL_LONG_DOT);
  lv_obj_align(src, LV_ALIGN_CENTER, 0, -112);

  md_title = mk_label(t, "", F_L, C_TEXT);
  lv_obj_set_width(md_title, 280);
  lv_obj_set_style_text_align(md_title, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(md_title, LV_LABEL_LONG_DOT);
  lv_obj_align(md_title, LV_ALIGN_CENTER, 0, -58);
  md_artist = mk_label(t, "", F_S, C_MUTED);
  lv_obj_set_width(md_artist, 260);
  lv_obj_set_style_text_align(md_artist, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(md_artist, LV_LABEL_LONG_DOT);
  lv_obj_align(md_artist, LV_ALIGN_CENTER, 0, -28);

  lv_obj_t *prev = mk_round_btn(t, 56, C_CARD_HI, ICON_PREV, I_M, C_TEXT, -92, 38, nullptr);
  lv_obj_add_event_cb(prev, md_skip_cb, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
  lv_obj_t *play = mk_round_btn(t, 84, C_CYAN, ICON_PLAY, I_L, C_INK, 0, 38, md_play_cb);
  md_play_icon = lv_obj_get_child(play, 0);
  lv_obj_t *next = mk_round_btn(t, 56, C_CARD_HI, ICON_NEXT, I_M, C_TEXT, 92, 38, nullptr);
  lv_obj_add_event_cb(next, md_skip_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);

  md_vol = mk_label(t, "Volume --", F_S, C_MUTED);
  lv_obj_align(md_vol, LV_ALIGN_CENTER, 0, 118);
  lv_obj_t *cap = mk_label(t, "MUSIC", F_S, C_CYAN);
  lv_obj_set_style_text_letter_space(cap, 2, 0);
  lv_obj_align(cap, LV_ALIGN_CENTER, 0, 176);
}

// ======================================================================
// Mac rings: CPU, RAM, disk, temperature as concentric rings
// ======================================================================

#define MAC_N 4
static const struct { const char *name, *detail; lv_color_t col; int r; } MAC[MAC_N] = {
    {"CPU", "Processor", C_CPU, 212}, {"RAM", "Memory in use", C_RAM, 184},
    {"Disk", "Storage used", C_DISK, 156}, {"Temp", "Thermal state", C_TEMP, 128}};
#define MAC_W 24
static lv_obj_t *mac_rings, *mac_tag[MAC_N], *mac_verdict, *mac_detail;
static BigNum mac_num;
static int mac_focus;
static const char *const THERM_WORD[] = {"Cool", "Warm", "Hot", "Critical"};

static int mac_value(int i) {
  switch (i) {
    case 0: return s_mac.cpu;
    case 1: return s_mac.ram;
    case 2: return s_mac.disk;
    default: return s_mac.therm < 0 ? -1 : (s_mac.therm + 1) * 25;
  }
}

#include "avatar_profiles.h"
#include "pixel_ui.h"

static bool mac_stats_open = false;
static uint8_t mac_rim_t = 0;  // 0 = avatar-first (dim thin pixel rim), 100 = stats-up (bright pixel rim)
static lv_obj_t *mac_crosshair, *mac_q_val[4], *mac_q_lbl[4];

static void mac_crosshair_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  const int16_t cx = (a.x1 + a.x2) / 2;
  const int16_t cy = (a.y1 + a.y2) / 2;
  // Dashed pixel crosshair matching Open-Air Crosshair (Variation A, Pixel theme)
  pixel_vline_draw(ctx, cx - 2, cy - 122, cy + 102, 4, 6, 14, lv_color_hex(0x3a3a44), LV_OPA_COVER);
  pixel_hline_draw(ctx, cx - 142, cx + 142, cy - 12, 6, 4, 14, lv_color_hex(0x3a3a44), LV_OPA_COVER);
}

static void mac_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  const lv_point_t c = {(lv_coord_t)(o->coords.x1 + CX), (lv_coord_t)(o->coords.y1 + CY)};
  const lv_opa_t base_opa = lv_obj_get_style_opa_recursive(o, LV_PART_MAIN);
  const int16_t block_sz = (int16_t)(7 + (4 * mac_rim_t) / 100);
  const lv_opa_t trk_opa = (lv_opa_t)((base_opa * (70 + (140 * mac_rim_t) / 100)) / 255);
  const lv_opa_t val_opa = (lv_opa_t)((base_opa * (78 + (177 * mac_rim_t) / 100)) / 255);
  // 4 segmented Pixel-Block LED quadrant arcs hugging bezel (r = 214): CPU, RAM, Disk, Temp
  static const int16_t A0[MAC_N] = {277, 7, 97, 187};
  static const int16_t SPAN = 76;
  const lv_color_t seg_col[MAC_N] = {
      mac_hot() ? C_RED : lv_color_hex(0x34d399),
      lv_color_hex(0x60a5fa),
      lv_color_hex(0xa78bfa),
      lv_color_hex(0xf59e0b)};
  for (int i = 0; i < MAC_N; i++) {
    pixel_arc_draw(ctx, c, 214, block_sz, A0[i], A0[i] + SPAN, lv_color_hex(0x22242c), trk_opa);
    const int v = LV_CLAMP(0, mac_value(i), 100);
    if (v > 0) {
      int sweep = LV_MAX(8, (SPAN * v) / 100);
      pixel_arc_draw(ctx, c, 214, block_sz, A0[i], A0[i] + sweep, seg_col[i], val_opa);
    }
  }
}

static void render_mac() {
  for (int i = 0; i < MAC_N; i++) lv_obj_add_flag(mac_tag[i], LV_OBJ_FLAG_HIDDEN);
  char buf[16];
  // 4 Open-Air Crosshair values: [0]=TEMP, [1]=CPU, [2]=DISK, [3]=RAM
  if (mac_q_val[0]) {
    lv_label_set_text(mac_q_val[0], s_mac.therm < 0 ? "--" : THERM_WORD[LV_MIN(s_mac.therm, 3)]);
  }
  if (mac_q_val[1]) {
    if (s_mac.cpu < 0) lv_label_set_text(mac_q_val[1], "--");
    else { snprintf(buf, sizeof buf, "%d%%", s_mac.cpu); lv_label_set_text(mac_q_val[1], buf); }
    lv_obj_set_style_text_color(mac_q_val[1], mac_hot() ? C_RED : lv_color_hex(0x34d399), 0);
  }
  if (mac_q_val[2]) {
    if (s_mac.disk < 0) lv_label_set_text(mac_q_val[2], "--");
    else { snprintf(buf, sizeof buf, "%d%%", s_mac.disk); lv_label_set_text(mac_q_val[2], buf); }
  }
  if (mac_q_val[3]) {
    if (s_mac.ram < 0) lv_label_set_text(mac_q_val[3], "--");
    else { snprintf(buf, sizeof buf, "%d%%", s_mac.ram); lv_label_set_text(mac_q_val[3], buf); }
  }
  lv_obj_invalidate(mac_rings);
}

static void mac_centre_cb(lv_event_t *) {
  mac_focus = (mac_focus + 1) % MAC_N;
  render_mac();
}

static ContextState s_ctx{};
static AgentsState s_agents{};
static uint8_t s_bright_level = 0;  // forces first apply on boot
static void run_scene(int i);
static lv_obj_t *cr_canvas, *cr_row[3], *cr_cat[3], *act_cat;
static uint8_t cr_step_tick = 0, act_tick = 0;

static uint8_t target_brightness(uint32_t idle) {
#if HB_ALWAYS_ON
  uint8_t base = s_mac.bright >= 0
      ? (uint8_t)(SYNC_MIN_BRIGHT + (LV_CLAMP(0, s_mac.bright, 100) * (SYNC_MAX_BRIGHT - SYNC_MIN_BRIGHT)) / 100)
      : (uint8_t)DEFAULT_BRIGHT;
  if (night_now() && idle > NIGHT_DIM_MS && !movie_active() && s_screen == UI_MAC) {
    return LV_MIN(base, (uint8_t)NIGHT_LEVEL);
  }
  return base;
#else
  const bool on_home = s_screen == UI_HOME;
  const uint32_t dim_ms = on_home ? HB_FACE_DIM_MS : HB_SCREEN_DIM_MS;
  const uint32_t off_ms = on_home ? HB_FACE_OFF_MS : HB_SCREEN_OFF_MS;
  if (s_face_down_off || idle > off_ms) return 0;
  if (idle > dim_ms) return 32;
  return s_mac.bright >= 0
      ? (uint8_t)(SYNC_MIN_BRIGHT + (LV_CLAMP(0, s_mac.bright, 100) * (SYNC_MAX_BRIGHT - SYNC_MIN_BRIGHT)) / 100)
      : (uint8_t)DEFAULT_BRIGHT;
#endif
}

static void update_face();

static void apply_brightness(uint8_t want) {
  if (want == s_bright_level) return;
  const bool was_awake = s_bright_level > 0;
  board_set_brightness(want);
  s_bright_level = want;
  s_awake = want > 0;
  if (!s_awake) face_on_sleep();
  else face_on_dim(want <= NIGHT_LEVEL);
  update_face();
  if (s_awake && !was_awake) {
    face_on_wake();
    lv_indev_t *indev = lv_indev_get_next(nullptr);
    if (indev && lv_indev_get_obj_act()) lv_indev_wait_release(indev);
    hb_refresh();
  }
}

#include "chonk_cat_stencils.h"
static lv_obj_t *mac_chonk, *mac_agent_dots[4];
static lv_obj_t *hero_wrap, *hero_cat, *hero_label, *hero_sub;
static uint8_t mac_chonk_step;
static uint8_t hero_step;
static int16_t hero_px = HERO_SCALE_MIN;
static bool hero_open = false;
static bool hero_closing = false;
static uint32_t hero_last_ms = 0;
static lv_timer_t *hero_hide_timer = nullptr;

static const AvatarProfile *active_profile() {
  return avatar_profile_pick(s_ctx, s_agents, s_mac, mac_hot(), movie_active(), night_now(),
                             s_event[0] ? s_event : nullptr);
}

static uint32_t chonk_accent_hex() {
  return active_profile()->accent_hex;
}

static void refresh_agent_dots() {
  static const uint32_t ST_COL[] = {0x34d399, 0xf59e0b, 0x60a5fa, 0xef4444};
  for (int i = 0; i < 4; i++) {
    if (!mac_agent_dots[i]) continue;
    if (i < s_agents.count) {
      lv_color_t c = lv_color_hex(ST_COL[LV_MIN((int)s_agents.sessions[i].state, 3)]);
      lv_obj_set_style_bg_color(mac_agent_dots[i], c, 0);
      lv_obj_clear_flag(mac_agent_dots[i], LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(mac_agent_dots[i], LV_OBJ_FLAG_HIDDEN);
    }
  }
}

static void hero_update_text() {
  if (!hero_sub) return;
  const AvatarProfile *p = active_profile();
  char buf[64];
  avatar_profile_caption(p, s_ctx, s_agents, s_mac, mac_hot(), movie_active(),
                         "", night_now(), s_view.pm25, s_event[0] ? s_event : nullptr,
                         buf, sizeof buf);
  if (hero_label) lv_label_set_text(hero_label, "");
  lv_label_set_text(hero_sub, buf);
  lv_obj_set_style_text_color(hero_sub, lv_color_hex(0xd6d0ca), 0);
}

static void hero_scale_exec_cb(void *, int32_t v) {
  // v in 0..100: 0 = Avatar-First (big centered cat, dim thin rim), 100 = Stats-Up (small cat, bright thick rim)
  mac_rim_t = (uint8_t)LV_CLAMP(0, v, 100);
  hero_px = (int16_t)(HERO_SCALE_MAX - ((HERO_SCALE_MAX - HERO_SCALE_MIN) * mac_rim_t) / 100);
  if (hero_cat) lv_obj_invalidate(hero_cat);
  if (mac_rings) lv_obj_invalidate(mac_rings);
}

static void hero_close_ready_cb(lv_anim_t *) {
  if (hero_closing && hero_wrap) {
    lv_obj_clear_flag(hero_wrap, LV_OBJ_FLAG_HIDDEN);
    if (mac_chonk) lv_obj_add_flag(mac_chonk, LV_OBJ_FLAG_HIDDEN);
    hero_open = true;
    hero_closing = false;
    mac_stats_open = false;
    mac_rim_t = 0;
    hero_px = HERO_SCALE_MAX;
    if (hero_sub) lv_obj_clear_flag(hero_sub, LV_OBJ_FLAG_HIDDEN);
    hero_update_text();
    lv_obj_invalidate(mac_rings);
    lv_obj_invalidate(hero_cat);
  }
}

static void hero_show_stats();

static void hero_close() {
  // Return to Avatar-First (default): grow cat back up, dim thin rim
  if (!hero_wrap) return;
  mac_stats_open = false;
  hero_closing = true;
  if (hero_hide_timer) {
    lv_timer_del(hero_hide_timer);
    hero_hide_timer = nullptr;
  }
  lv_obj_clear_flag(hero_wrap, LV_OBJ_FLAG_HIDDEN);
  if (hero_sub) lv_obj_clear_flag(hero_sub, LV_OBJ_FLAG_HIDDEN);
  hero_update_text();

  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, hero_cat);
  lv_anim_set_values(&a, mac_rim_t, 0);
  lv_anim_set_time(&a, 240);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_exec_cb(&a, hero_scale_exec_cb);
  lv_anim_set_ready_cb(&a, hero_close_ready_cb);
  lv_anim_start(&a);
}

static void hero_hide_timer_cb(lv_timer_t *) {
  hero_hide_timer = nullptr;
  hero_close();
}

static void hero_stats_ready_cb(lv_anim_t *) {
  if (mac_stats_open && hero_wrap) {
    lv_obj_add_flag(hero_wrap, LV_OBJ_FLAG_HIDDEN);
    hero_open = false;
    mac_rim_t = 100;
    render_mac();
  }
}

static void hero_show_stats() {
  // Shrink cat down to 6 o'clock, brighten segmented rim, show stats in center
  if (!hero_wrap) return;
  mac_stats_open = true;
  hero_closing = false;
  hero_open = false;
  if (hero_sub) lv_obj_add_flag(hero_sub, LV_OBJ_FLAG_HIDDEN);
  if (mac_chonk) lv_obj_clear_flag(mac_chonk, LV_OBJ_FLAG_HIDDEN);

  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, hero_cat);
  lv_anim_set_values(&a, mac_rim_t, 100);
  lv_anim_set_time(&a, 240);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_exec_cb(&a, hero_scale_exec_cb);
  lv_anim_set_ready_cb(&a, hero_stats_ready_cb);
  lv_anim_start(&a);

  if (hero_hide_timer) lv_timer_del(hero_hide_timer);
  hero_hide_timer = lv_timer_create(hero_hide_timer_cb, HERO_SHOW_MS, nullptr);
  lv_timer_set_repeat_count(hero_hide_timer, 1);
}

static void hero_show() {
  hero_close();
}

static void hero_cat_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  const AvatarProfile *p = active_profile();
  ChonkFrameId fid = p->frames[hero_step % p->frame_count];
  int16_t dx = p->bob_amp_x ? (int16_t)((hero_step & 1) ? p->bob_amp_x : -p->bob_amp_x) : 0;
  int16_t dy = p->bob_amp_y ? (int16_t)((hero_step & 1) ? p->bob_amp_y : 0) : 0;
  chonk_draw_centered(ctx, fid, (a.x1 + a.x2) / 2 + dx, (a.y1 + a.y2) / 2 + dy,
                      (uint8_t)LV_CLAMP(HERO_SCALE_MIN, hero_px, HERO_SCALE_MAX),
                      lv_color_hex(p->accent_hex), lv_color_hex(p->spark_hex), false);
}

static void hero_tap_cb(lv_event_t *) {
  // Tap anywhere on Avatar-First -> shrink cat & brighten segmented rim stats
  hero_show_stats();
}

static void mac_chonk_tap_cb(lv_event_t *) {
  // Tap small cat in Stats mode -> smoothly return to Avatar-First
  hero_close();
}

static void mac_chonk_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  const AvatarProfile *p = active_profile();
  ChonkFrameId fid = p->frames[mac_chonk_step % p->frame_count];
  chonk_draw_centered(ctx, fid, (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2, 5,
                      lv_color_hex(p->accent_hex), lv_color_hex(p->spark_hex), false);
}

static void mac_chonk_tick_cb(lv_timer_t *) {
  if (s_screen == UI_PET) {
    watch_pet_tick();
    return;
  }
  if (s_screen == UI_MUSIC) {
    HbMedia *mm = media_sel();
    watch_eq_tick(mm && !strcmp(mm->state, "playing"));
    return;
  }
  if (s_screen == UI_CREW && cr_canvas) {
    cr_step_tick++;
    for (int i = 0; i < 3; i++) if (cr_cat[i] && !lv_obj_has_flag(cr_row[i], LV_OBJ_FLAG_HIDDEN)) lv_obj_invalidate(cr_cat[i]);
    return;
  }
  if (s_screen == UI_CLOCK && act_cat) {
    act_tick++;
    lv_obj_invalidate(act_cat);
    return;
  }
  if (s_screen != UI_MAC || !s_awake || chonk_popin_visible()) return;
  if (!mac_stats_open && hero_open) {
    hero_step++;
    if (hero_cat) lv_obj_invalidate(hero_cat);
    return;
  }
  mac_chonk_step++;
  if (mac_chonk) lv_obj_invalidate(mac_chonk);
}

static void build_mac(lv_obj_t *t) {
  mac_rings = mk_blank(t);
  lv_obj_set_size(mac_rings, SCR, SCR);
  lv_obj_clear_flag(mac_rings, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(mac_rings, mac_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  for (int i = 0; i < MAC_N; i++) {
    mac_tag[i] = mk_label(t, "", F_S, C_INK);
    lv_obj_set_style_bg_color(mac_tag[i], MAC[i].col, 0);
    lv_obj_set_style_bg_opa(mac_tag[i], LV_OPA_COVER, 0);
    lv_obj_set_style_radius(mac_tag[i], 10, 0);
    lv_obj_set_style_pad_hor(mac_tag[i], 8, 0);
    lv_obj_set_style_pad_ver(mac_tag[i], 1, 0);
    lv_obj_add_flag(mac_tag[i], LV_OBJ_FLAG_HIDDEN);
  }
  lv_obj_t *centre = mk_blank(t);
  lv_obj_set_size(centre, 200, 200);
  lv_obj_set_style_radius(centre, LV_RADIUS_CIRCLE, 0);
  lv_obj_center(centre);
  lv_obj_add_flag(centre, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(centre, mac_centre_cb, LV_EVENT_CLICKED, nullptr);
  mac_verdict = mk_label(t, "", F_S, C_GREEN);
  lv_obj_add_flag(mac_verdict, LV_OBJ_FLAG_HIDDEN);
  mac_num = mk_bignum(t, C_CPU, 6);
  lv_obj_add_flag(mac_num.row, LV_OBJ_FLAG_HIDDEN);
  mac_detail = mk_label(t, "", F_S, C_MUTED);
  lv_obj_add_flag(mac_detail, LV_OBJ_FLAG_HIDDEN);

  // Open-Air Crosshair Stats-Up (Variation A, Pixel theme)
  mac_crosshair = mk_blank(t);
  lv_obj_set_size(mac_crosshair, SCR, SCR);
  lv_obj_clear_flag(mac_crosshair, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(mac_crosshair, mac_crosshair_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  static const int16_t QX[4] = {-71, 71, -71, 71};
  static const int16_t QY[4] = {-65, -65, 43, 43};
  static const char *const QL[4] = {"TEMP", "CPU", "DISK", "RAM"};
  static const uint32_t QC[4] = {0xf59e0b, 0x34d399, 0xa78bfa, 0x60a5fa};
  for (int i = 0; i < 4; i++) {
    mac_q_val[i] = mk_label(mac_crosshair, "--", F_XL, lv_color_hex(QC[i]));
    lv_obj_align(mac_q_val[i], LV_ALIGN_CENTER, QX[i], QY[i] - 8);
    mac_q_lbl[i] = mk_label(mac_crosshair, QL[i], F_S, lv_color_hex(0x7e7974));
    lv_obj_align(mac_q_lbl[i], LV_ALIGN_CENTER, QX[i], QY[i] + 24);
  }

  // Orbit agent status dots flanking the small Stepped Chonk Cat
  static const int16_t DOT_X[4] = {-56, -42, 42, 56};
  for (int i = 0; i < 4; i++) {
    mac_agent_dots[i] = mk_blank(t);
    lv_obj_set_size(mac_agent_dots[i], 8, 8);
    lv_obj_set_style_radius(mac_agent_dots[i], LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(mac_agent_dots[i], LV_OPA_COVER, 0);
    lv_obj_align(mac_agent_dots[i], LV_ALIGN_BOTTOM_MID, DOT_X[i], -46);
    lv_obj_add_flag(mac_agent_dots[i], LV_OBJ_FLAG_HIDDEN);
  }

  mac_chonk = mk_blank(t);
  lv_obj_set_size(mac_chonk, 84, 68);
  lv_obj_align(mac_chonk, LV_ALIGN_BOTTOM_MID, 0, -24);
  lv_obj_add_flag(mac_chonk, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(mac_chonk, mac_chonk_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_add_event_cb(mac_chonk, mac_chonk_tap_cb, LV_EVENT_CLICKED, nullptr);

  // Avatar-First DEFAULT layer: transparent center so the dim Segmented Thin Rim stays visible!
  hero_wrap = mk_blank(t);
  lv_obj_set_size(hero_wrap, 390, 390);
  lv_obj_center(hero_wrap);
  lv_obj_set_style_radius(hero_wrap, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(hero_wrap, C_BG, 0);
  lv_obj_set_style_bg_opa(hero_wrap, LV_OPA_COVER, 0);
  lv_obj_add_flag(hero_wrap, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(hero_wrap, hero_tap_cb, LV_EVENT_CLICKED, nullptr);

  hero_cat = mk_blank(hero_wrap);
  lv_obj_set_size(hero_cat, 280, 236);
  lv_obj_align(hero_cat, LV_ALIGN_CENTER, 0, -20);
  lv_obj_clear_flag(hero_cat, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(hero_cat, hero_cat_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);

  hero_label = mk_label(hero_wrap, "", F_S, C_MUTED);
  lv_obj_add_flag(hero_label, LV_OBJ_FLAG_HIDDEN);

  // Smart context caption right below the big avatar
  hero_sub = mk_label(hero_wrap, "All good", F_S, lv_color_hex(0xd6d0ca));
  lv_obj_set_width(hero_sub, 270);
  lv_obj_set_style_text_align(hero_sub, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(hero_sub, LV_LABEL_LONG_DOT);
  lv_obj_align(hero_sub, LV_ALIGN_CENTER, 0, 118);

  hero_open = true;
  mac_stats_open = false;
  mac_rim_t = 0;
  hero_px = HERO_SCALE_MAX;
  hero_last_ms = lv_tick_get();
  hero_update_text();
  lv_timer_create(mac_chonk_tick_cb, 300, nullptr);
}

// ======================================================================
// Clock & news
// ======================================================================

static lv_obj_t *ck_date, *ck_time, *ck_temp, *ck_hum, *ck_air, *ck_air_icon, *ck_power, *ck_print, *ck_print_ring,
    *ck_print_text, *ck_event_icon, *ck_event;

static void ck_print_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  const int half = lv_obj_get_width(o) / 2;
  const lv_point_t c = {(lv_coord_t)(o->coords.x1 + half), (lv_coord_t)(o->coords.y1 + half)};
  const lv_opa_t opa = lv_obj_get_style_opa_recursive(o, LV_PART_MAIN);
  fast_ring_draw(ctx, c, half, 5, 0, 360, C_TRACK, opa, false);
  const int v = (int)s_view.printer_progress;
  if (v > 0) fast_ring_draw(ctx, c, half, 5, 270, 270 + 360 * LV_MIN(v, 100) / 100, C_GREEN, opa, true);
}

static void render_clock() {
  time_t now = time(nullptr);
  char buf[64];
  if (now > 1700000000) {
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(buf, sizeof buf, "%H:%M", &tm);
    if (strcmp(buf, lv_label_get_text(ck_time))) lv_label_set_text(ck_time, buf);
    strftime(buf, sizeof buf, "%A, %d %B", &tm);
    if (strcmp(buf, lv_label_get_text(ck_date))) lv_label_set_text(ck_date, buf);
  }
  // lv_label_set_text_fmt has no float support: format floats with snprintf.
  if (!isnan(s_view.temperature)) {
    snprintf(buf, sizeof buf, "%.0f\xC2\xB0", s_view.temperature);
    lv_label_set_text(ck_temp, buf);
  }
  if (!isnan(s_view.humidity)) {
    snprintf(buf, sizeof buf, "%.0f%%", s_view.humidity);
    lv_label_set_text(ck_hum, buf);
  }
  if (s_view.pm25 >= 0) {
    lv_label_set_text_fmt(ck_air, "Air %d", s_view.pm25);
    lv_obj_set_style_text_color(ck_air_icon, s_view.pm25 <= 35 ? C_AIR : s_view.pm25 <= 75 ? C_AMBER : C_RED, 0);
  }
  float w = 0;
  for (int i = 0; i < s_view.entity_count; i++)
    if (s_view.entities[i].on && !isnan(s_view.entities[i].power)) w += s_view.entities[i].power;
  lv_label_set_text_fmt(ck_power, "%d W now", (int)(w + 0.5f));
  if (printer_active()) {
    char left[16];
    fmt_minutes(left, sizeof left, s_view.printer_remaining);
    snprintf(buf, sizeof buf, "Printing %.0f%%  \xC2\xB7  %s left", s_view.printer_progress, left);
    lv_label_set_text(ck_print_text, buf);
    lv_obj_clear_flag(ck_print, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(ck_print_ring);
  } else {
    lv_obj_add_flag(ck_print, LV_OBJ_FLAG_HIDDEN);
  }
  if (s_event[0]) {
    const int mins = now > s_event_at && s_event_at > 1700000000 ? (int)((now - s_event_at) / 60) : 0;
    if (mins < 1) snprintf(buf, sizeof buf, "%s \xC2\xB7 just now", s_event);
    else if (mins < 60) snprintf(buf, sizeof buf, "%s \xC2\xB7 %d min ago", s_event, mins);
    else snprintf(buf, sizeof buf, "%s \xC2\xB7 %dh ago", s_event, mins / 60);
    lv_label_set_text(ck_event, buf);
    lv_obj_set_style_text_color(ck_event_icon, C_PALE, 0);
  } else {
    lv_label_set_text(ck_event, "All quiet at home");
    lv_obj_set_style_text_color(ck_event_icon, C_GREEN, 0);
  }
}

static lv_obj_t *ck_item(lv_obj_t *row, const char *icon, lv_color_t c, lv_obj_t **icon_out) {
  lv_obj_t *it = mk_chip(row, icon, c, "--", nullptr, nullptr, nullptr);
  if (icon_out) *icon_out = lv_obj_get_child(it, 0);
  return lv_obj_get_child(it, 1);
}

static void build_clock(lv_obj_t *t) {
  ck_date = mk_label(t, "", F_M, C_MUTED);
  lv_obj_align(ck_date, LV_ALIGN_CENTER, 0, -134);
  ck_time = mk_label(t, "--:--", F_NUM, C_TEXT);
  lv_obj_align(ck_time, LV_ALIGN_CENTER, 0, -72);
  lv_obj_t *row = mk_row(t, 8);
  lv_obj_align(row, LV_ALIGN_CENTER, 0, 2);
  ck_temp = ck_item(row, ICON_THERMO, C_AMBER, nullptr);
  ck_hum = ck_item(row, ICON_DROP, C_DISK, nullptr);
  ck_air = ck_item(row, ICON_AIR, C_AIR, &ck_air_icon);

  lv_obj_t *prow = mk_row(t, 6);
  lv_obj_align(prow, LV_ALIGN_CENTER, 0, 46);
  mk_label(prow, ICON_BOLT, I_S, C_RAM);
  ck_power = mk_label(prow, "-- W now", F_S, C_MUTED);

  ck_print = mk_row(t, 10);
  lv_obj_align(ck_print, LV_ALIGN_CENTER, 0, 88);
  ck_print_ring = mk_blank(ck_print);
  lv_obj_set_size(ck_print_ring, 42, 42);
  lv_obj_add_event_cb(ck_print_ring, ck_print_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_center(mk_label(ck_print_ring, ICON_PRINT, I_S, C_GREEN));
  ck_print_text = mk_label(ck_print, "", F_S, C_TEXT);
  lv_obj_add_flag(ck_print, LV_OBJ_FLAG_HIDDEN);

  lv_obj_t *erow = mk_row(t, 8);
  lv_obj_align(erow, LV_ALIGN_CENTER, 0, 136);
  ck_event_icon = mk_label(erow, ICON_DOOR, I_S, C_GREEN);
  ck_event = mk_label(erow, "", F_S, C_TEXT);
  lv_obj_set_style_max_width(ck_event, 260, 0);
  lv_label_set_long_mode(ck_event, LV_LABEL_LONG_DOT);
}

// ======================================================================
// Screens: open / close the overlays
// ======================================================================

static int s_ov_dx[UI_SCREEN_COUNT], s_ov_dy[UI_SCREEN_COUNT];

static bool face_showing() {
  return s_awake && (movie_active() || !lv_obj_has_flag(home, LV_OBJ_FLAG_HIDDEN));
}
static void update_face() { face_set_visible(face_showing()); }

static int ov_index(lv_obj_t *o) {
  for (int i = 1; i < UI_SCREEN_COUNT; i++)
    if (ov[i] == o) return i;
  return 0;
}

// v: 0 = out, 255 = in.
static void ov_anim_cb(void *o, int32_t v) {
  lv_obj_t *obj = (lv_obj_t *)o;
  const int i = ov_index(obj);
  lv_obj_set_style_opa(obj, (lv_opa_t)v, 0);
  lv_obj_set_style_translate_x(obj, (lv_coord_t)(s_ov_dx[i] * (255 - v) / 255), 0);
  lv_obj_set_style_translate_y(obj, (lv_coord_t)(s_ov_dy[i] * (255 - v) / 255), 0);
}

static void ov_opened_cb(lv_anim_t *) {
  if (s_screen != UI_HOME) lv_obj_add_flag(home, LV_OBJ_FLAG_HIDDEN);  // stop drawing Pumpkin under it
  update_face();
}

static void ov_closed_cb(lv_anim_t *a) {
  lv_obj_t *o = (lv_obj_t *)a->var;
  if (ov[s_screen] != o) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  ov_anim_cb(o, 255);
}

// ======================================================================
// Room (SWIPE <-): Variation A - Pixel Radial Quadrant Arcs
// ======================================================================

static lv_obj_t *rm_canvas, *rm_temp, *rm_sub, *rm_mode;
static uint8_t rm_active = 1;  // 0=WORK, 1=MOVIE, 2=SLEEP, 3=AIR

static void rm_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  const lv_point_t c = {(lv_coord_t)(o->coords.x1 + CX), (lv_coord_t)(o->coords.y1 + CY)};
  static const int16_t A0[4] = {235, 325, 55, 145};  // 12=270, 3=0, 6=90, 9=180
  static const uint32_t COL[4] = {0xf59e0b, 0xf2994a, 0x818cf8, 0x5fd4e6};
  for (int i = 0; i < 4; i++) {
    bool on = (i == rm_active);
    pixel_arc_draw(ctx, c, 206, on ? 15 : 9, A0[i], A0[i] + 70, lv_color_hex(COL[i]), on ? LV_OPA_COVER : 75);
  }
}

static void render_room_pixel() {
  if (!rm_temp) return;
  char buf[40];
  if (!isnan(s_view.temperature)) {
    snprintf(buf, sizeof buf, "%.0f\xC2\xB0", s_view.temperature);
    lv_label_set_text(rm_temp, buf);
  } else {
    lv_label_set_text(rm_temp, "--\xC2\xB0");
  }
  if (s_view.pm25 >= 0 && !isnan(s_view.humidity)) {
    snprintf(buf, sizeof buf, "AIR %d \xC2\xB7 HUM %.0f%%", s_view.pm25, s_view.humidity);
  } else if (s_view.pm25 >= 0) {
    snprintf(buf, sizeof buf, "AIR %d", s_view.pm25);
  } else {
    snprintf(buf, sizeof buf, "ROOM CALM");
  }
  lv_label_set_text(rm_sub, buf);
  static const char *const MNAME[4] = {"WORK", "MOVIE", "SLEEP", "AIR"};
  static const uint32_t MCOL[4] = {0xf59e0b, 0xf2994a, 0x818cf8, 0x5fd4e6};
  lv_label_set_text(rm_mode, MNAME[rm_active & 3]);
  lv_obj_set_style_text_color(rm_mode, lv_color_hex(MCOL[rm_active & 3]), 0);
  if (rm_canvas) lv_obj_invalidate(rm_canvas);
}

static void rm_tap_cb(lv_event_t *) {
  lv_point_t p;
  lv_indev_get_point(lv_indev_get_act(), &p);
  float a = compass((float)(p.x - CX), (float)(p.y - CY));
  int q = (a >= 315 || a < 45) ? 0 : (a < 135) ? 1 : (a < 225) ? 2 : 3;
  rm_active = (uint8_t)q;
  if (q == 0) run_scene(2);       // Focus / Work
  else if (q == 1) run_scene(0);  // Movie
  else if (q == 2) run_scene(3);  // Sleep
  else {
    HbEntity *f = purifier();
    if (f) command_mode(*f, f->on ? "auto" : "favorite");
    else show_toast("Air purifier toggle", true);
  }
  render_room_pixel();
}

static void build_room_pixel(lv_obj_t *t) {
  rm_canvas = mk_blank(t);
  lv_obj_set_size(rm_canvas, SCR, SCR);
  lv_obj_set_style_bg_color(rm_canvas, C_BG, 0);
  lv_obj_set_style_bg_opa(rm_canvas, LV_OPA_COVER, 0);
  lv_obj_add_flag(rm_canvas, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(rm_canvas, rm_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_add_event_cb(rm_canvas, rm_tap_cb, LV_EVENT_CLICKED, nullptr);

  rm_mode = mk_label(rm_canvas, "MOVIE", F_S, lv_color_hex(0xf2994a));
  lv_obj_align(rm_mode, LV_ALIGN_CENTER, 0, -56);
  rm_temp = mk_label(rm_canvas, "--\xC2\xB0", F_XL, C_TEXT);
  lv_obj_align(rm_temp, LV_ALIGN_CENTER, 0, -6);
  rm_sub = mk_label(rm_canvas, "ROOM", F_S, lv_color_hex(0x5fd4e6));
  lv_obj_align(rm_sub, LV_ALIGN_CENTER, 0, 38);

  // Subtle edge quadrant labels
  lv_obj_t *l0 = mk_label(rm_canvas, "WORK", F_S, lv_color_hex(0x888480));
  lv_obj_align(l0, LV_ALIGN_CENTER, 0, -162);
  lv_obj_t *l1 = mk_label(rm_canvas, "MOVIE", F_S, lv_color_hex(0x888480));
  lv_obj_align(l1, LV_ALIGN_CENTER, 144, 0);
  lv_obj_t *l2 = mk_label(rm_canvas, "SLEEP", F_S, lv_color_hex(0x888480));
  lv_obj_align(l2, LV_ALIGN_CENTER, 0, 162);
  lv_obj_t *l3 = mk_label(rm_canvas, "AIR", F_S, lv_color_hex(0x888480));
  lv_obj_align(l3, LV_ALIGN_CENTER, -148, 0);
}

// ======================================================================
// Crew (SWIPE UP): Variation A - Claude + Gemini Split Arc + Rows (Pixel)
// ======================================================================

static lv_obj_t *cr_cld_lbl, *cr_gem_lbl;
static lv_obj_t *cr_repo[3], *cr_step[3], *cr_tag[3];

static bool is_gemini_session(const AgentInfo &a) {
  if (a.provider[0]) return strcasecmp(a.provider, "gemini") == 0;
  return strcasestr(a.id, "gem") || strcasestr(a.repo, "gem") || strcasestr(a.task, "gem");
}

static void cr_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  const lv_point_t c = {(lv_coord_t)(o->coords.x1 + CX), (lv_coord_t)(o->coords.y1 + CY)};
  // Left arc = Claude quota (amber), Right arc = Gemini quota (blue)
  int cld_pct = s_agents.usage_pct >= 0 ? LV_CLAMP(0, s_agents.usage_pct, 100) : 0;
  int gem_pct = s_agents.gemini_usage_pct >= 0 ? LV_CLAMP(0, s_agents.gemini_usage_pct, 100) : 0;
  pixel_arc_draw(ctx, c, 212, 10, 100, 260, lv_color_hex(0x22242c), 180);
  if (cld_pct > 0) pixel_arc_draw(ctx, c, 212, 10, 100, 100 + (160 * cld_pct) / 100, lv_color_hex(0xf59e0b), LV_OPA_COVER);
  pixel_arc_draw(ctx, c, 212, 10, -80, 80, lv_color_hex(0x22242c), 180);
  if (gem_pct > 0) pixel_arc_draw(ctx, c, 212, 10, -80, -80 + (160 * gem_pct) / 100, lv_color_hex(0x60a5fa), LV_OPA_COVER);
  // Dashed pixel row dividers
  pixel_hline_draw(ctx, c.x - 146, c.x + 146, c.y - 36, 6, 3, 14, lv_color_hex(0x2c2c38), LV_OPA_COVER);
  pixel_hline_draw(ctx, c.x - 146, c.x + 146, c.y + 48, 6, 3, 14, lv_color_hex(0x2c2c38), LV_OPA_COVER);
}

static void cr_cat_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  int idx = (int)(intptr_t)lv_event_get_user_data(e);
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  if (idx >= s_agents.count) {
    chonk_draw_centered(ctx, CHONK_IDLE_0, (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2, 4,
                        lv_color_hex(0x3a3a44), lv_color_hex(0x555562), false);
    return;
  }
  const AgentInfo &ag = s_agents.sessions[idx];
  ChonkFrameId fid = ag.state == AGENT_WAITING ? ((cr_step_tick & 1) ? CHONK_WAITING_0 : CHONK_WAITING_1)
                   : ag.state == AGENT_DONE    ? CHONK_DONE
                   : ag.state == AGENT_ERROR   ? CHONK_ERROR
                                               : ((cr_step_tick & 1) ? CHONK_WORKING_0 : CHONK_WORKING_1);
  uint32_t col = ag.state == AGENT_WAITING ? 0xf59e0b
               : ag.state == AGENT_ERROR   ? 0xef4444
               : is_gemini_session(ag)     ? 0x60a5fa
                                           : 0x34d399;
  chonk_draw_centered(ctx, fid, (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2, 4,
                      lv_color_hex(col), lv_color_hex(0xffd166), false);
}

static void cr_row_tap_cb(lv_event_t *e) {
  int idx = (int)(intptr_t)lv_event_get_user_data(e);
  if (idx < s_agents.count && s_agents.sessions[idx].id[0]) {
    companion_focus_session(s_agents.sessions[idx].id);
    show_toast("Focusing session", true);
  }
}

static void render_crew() {
  if (!cr_canvas) return;
  char buf[32];
  if (s_agents.usage_pct >= 0) snprintf(buf, sizeof buf, "CLD %d%%", s_agents.usage_pct);
  else snprintf(buf, sizeof buf, "CLD --");
  lv_label_set_text(cr_cld_lbl, buf);
  if (s_agents.gemini_usage_pct >= 0) snprintf(buf, sizeof buf, "GEM %d%%", s_agents.gemini_usage_pct);
  else snprintf(buf, sizeof buf, "GEM --");
  lv_label_set_text(cr_gem_lbl, buf);

  for (int i = 0; i < 3; i++) {
    if (i < s_agents.count) {
      const AgentInfo &a = s_agents.sessions[i];
      bool gem = is_gemini_session(a);
      lv_label_set_text(cr_repo[i], a.repo[0] ? a.repo : "session");
      const char *st = a.state == AGENT_WAITING ? "Needs input"
                     : a.state == AGENT_DONE    ? "Done"
                     : a.state == AGENT_ERROR   ? "Error"
                                                : (a.step[0] ? a.step : "Working");
      lv_label_set_text(cr_step[i], st);
      lv_label_set_text(cr_tag[i], gem ? "GEM" : "CLD");
      lv_obj_set_style_text_color(cr_tag[i], lv_color_hex(gem ? 0x60a5fa : 0xf59e0b), 0);
      lv_obj_clear_flag(cr_row[i], LV_OBJ_FLAG_HIDDEN);
      lv_obj_invalidate(cr_cat[i]);
    } else if (i == 0 && s_agents.count == 0) {
      lv_label_set_text(cr_repo[i], "No active agents");
      lv_label_set_text(cr_step[i], "Claude & Gemini idle");
      lv_label_set_text(cr_tag[i], "--");
      lv_obj_set_style_text_color(cr_tag[i], C_MUTED, 0);
      lv_obj_clear_flag(cr_row[i], LV_OBJ_FLAG_HIDDEN);
      lv_obj_invalidate(cr_cat[i]);
    } else {
      lv_obj_add_flag(cr_row[i], LV_OBJ_FLAG_HIDDEN);
    }
  }
  lv_obj_invalidate(cr_canvas);
}

static void build_crew(lv_obj_t *t) {
  cr_canvas = mk_blank(t);
  lv_obj_set_size(cr_canvas, SCR, SCR);
  lv_obj_add_event_cb(cr_canvas, cr_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);

  cr_cld_lbl = mk_label(t, "CLD --", F_S, lv_color_hex(0xf59e0b));
  lv_obj_align(cr_cld_lbl, LV_ALIGN_CENTER, -68, -142);
  cr_gem_lbl = mk_label(t, "GEM --", F_S, lv_color_hex(0x60a5fa));
  lv_obj_align(cr_gem_lbl, LV_ALIGN_CENTER, 68, -142);

  static const int16_t RY[3] = {-76, 8, 92};
  for (int i = 0; i < 3; i++) {
    cr_row[i] = mk_blank(t);
    lv_obj_set_size(cr_row[i], 308, 66);
    lv_obj_align(cr_row[i], LV_ALIGN_CENTER, 0, RY[i]);
    lv_obj_add_flag(cr_row[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(cr_row[i], cr_row_tap_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

    cr_cat[i] = mk_blank(cr_row[i]);
    lv_obj_set_size(cr_cat[i], 54, 46);
    lv_obj_align(cr_cat[i], LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_clear_flag(cr_cat[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(cr_cat[i], cr_cat_draw_cb, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)i);

    cr_repo[i] = mk_label(cr_row[i], "", F_M, C_TEXT);
    lv_obj_set_width(cr_repo[i], 190);
    lv_label_set_long_mode(cr_repo[i], LV_LABEL_LONG_DOT);
    lv_obj_align(cr_repo[i], LV_ALIGN_LEFT_MID, 60, -12);

    cr_step[i] = mk_label(cr_row[i], "", F_S, C_MUTED);
    lv_obj_set_width(cr_step[i], 190);
    lv_label_set_long_mode(cr_step[i], LV_LABEL_LONG_DOT);
    lv_obj_align(cr_step[i], LV_ALIGN_LEFT_MID, 60, 14);

    cr_tag[i] = mk_label(cr_row[i], "", F_S, lv_color_hex(0xf59e0b));
    lv_obj_align(cr_tag[i], LV_ALIGN_RIGHT_MID, -4, 0);
  }
}

// ======================================================================
// Desk Action Hub (SWIPE DOWN): Variation D - Rotary Action Wheel (Pixel)
// ======================================================================

static lv_obj_t *act_canvas;

static void act_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  const lv_point_t c = {(lv_coord_t)(o->coords.x1 + CX), (lv_coord_t)(o->coords.y1 + CY)};
  static const int16_t A0[4] = {276, 6, 96, 186};
  static const uint32_t COL[4] = {0xf2994a, 0x34d399, 0x818cf8, 0x5fd4e6};
  for (int i = 0; i < 4; i++) {
    pixel_arc_draw(ctx, c, 204, 15, A0[i], A0[i] + 78, lv_color_hex(COL[i]), LV_OPA_COVER);
    pixel_arc_draw(ctx, c, 174, 8, A0[i] + 4, A0[i] + 74, lv_color_hex(COL[i]), 70);
  }
}

static void act_cat_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  chonk_draw_centered(ctx, (act_tick & 1) ? CHONK_IDLE_1 : CHONK_IDLE_0,
                      (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2, 8,
                      lv_color_hex(0xe07a5f), lv_color_hex(0xffd166), false);
}

static void act_tap_cb(lv_event_t *) {
  lv_point_t p;
  lv_indev_get_point(lv_indev_get_act(), &p);
  float a = compass((float)(p.x - CX), (float)(p.y - CY));
  if (a < 90) run_scene(0);       // MOVIE (top-right)
  else if (a < 180) run_scene(2); // WORK (bottom-right)
  else if (a < 270) run_scene(3); // SLEEP (bottom-left)
  else {
    HbEntity *f = purifier();
    if (f) command_mode(*f, f->on ? "auto" : "favorite");
    else show_toast("Air purifier toggle", true);
  }
}

static void build_action_wheel(lv_obj_t *t) {
  act_canvas = mk_blank(t);
  lv_obj_set_size(act_canvas, SCR, SCR);
  lv_obj_set_style_bg_color(act_canvas, C_BG, 0);
  lv_obj_set_style_bg_opa(act_canvas, LV_OPA_COVER, 0);
  lv_obj_add_flag(act_canvas, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(act_canvas, act_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_add_event_cb(act_canvas, act_tap_cb, LV_EVENT_CLICKED, nullptr);

  act_cat = mk_blank(act_canvas);
  lv_obj_set_size(act_cat, 108, 92);
  lv_obj_center(act_cat);
  lv_obj_clear_flag(act_cat, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(act_cat, act_cat_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);

  static const int16_t LX[4] = {92, 92, -92, -92};
  static const int16_t LY[4] = {-92, 92, 92, -92};
  static const char *const LL[4] = {"MOVIE", "WORK", "SLEEP", "AIR"};
  static const uint32_t LC[4] = {0xf2994a, 0x34d399, 0x818cf8, 0x5fd4e6};
  for (int i = 0; i < 4; i++) {
    lv_obj_t *lb = mk_label(act_canvas, LL[i], F_S, lv_color_hex(LC[i]));
    lv_obj_align(lb, LV_ALIGN_CENTER, LX[i], LY[i]);
  }
}

static void tile_room_scene_cb(int q) {
  if (q == 0) run_scene(2);       // WORK
  else if (q == 1) run_scene(0);  // MOVIE
  else if (q == 2) run_scene(3);  // SLEEP
  else {
    HbEntity *f = purifier();
    if (f) command_mode(*f, f->on ? "auto" : "favorite");
    else show_toast("Air purifier toggle", true);
  }
}

static void render_screen(int s) {
  switch (s) {
    case UI_LIGHTS: render_room_pixel(); break;
    case UI_MUSIC: render_music(); break;
    case UI_MAC: render_mac(); break;
    case UI_CLOCK: if (act_canvas) lv_obj_invalidate(act_canvas); break;
    case UI_CREW: render_crew(); break;
    case UI_PET: watch_pet_tick(); break;
    case UI_TILES:
      watch_tiles_set_room(s_view.temperature, s_view.humidity, s_view.pm25, tile_room_scene_cb);
      watch_tiles_render();
      break;
    default: break;
  }
}

static void finish_all_anims() {
  for (int i = 1; i < UI_SCREEN_COUNT; i++) lv_anim_del(ov[i], ov_anim_cb);
  for (int i = 1; i < UI_SCREEN_COUNT; i++) {
    ov_anim_cb(ov[i], 255);
    if (i != s_screen) lv_obj_add_flag(ov[i], LV_OBJ_FLAG_HIDDEN);
  }
}

// from_dx / from_dy: where the overlay slides in from (px), matching the swipe.
static void open_screen(int s, int from_dx, int from_dy, bool anim) {
  anim = anim && OVERLAY_ANIM;
  if (s <= UI_HOME || s >= UI_SCREEN_COUNT || s == s_screen || movie_active()) return;
  if (s != UI_MAC) hb_refresh();
  if (s == UI_CLOCK && s_event_new) {  // seen: the top collar arc goes quiet
    s_event_new = false;
    render_collar();
  }
  const int prev = s_screen;
  s_screen = s;
  finish_all_anims();
  if (prev != UI_HOME) lv_obj_add_flag(ov[prev], LV_OBJ_FLAG_HIDDEN);
  render_screen(s);
  s_ov_dx[s] = from_dx, s_ov_dy[s] = from_dy;
  lv_obj_t *o = ov[s];
  lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
  if (!anim) {
    ov_anim_cb(o, 255);
    ov_opened_cb(nullptr);
    return;
  }
  ov_anim_cb(o, 0);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, o);
  lv_anim_set_exec_cb(&a, ov_anim_cb);
  lv_anim_set_values(&a, 0, 255);
  lv_anim_set_time(&a, 170);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_ready_cb(&a, ov_opened_cb);
  lv_anim_start(&a);
}

static void close_to_home(bool anim) {
  anim = anim && OVERLAY_ANIM;
  if (s_screen == UI_HOME) return;
  lv_obj_t *o = ov[s_screen];
  s_screen = UI_HOME;
  finish_all_anims();
  lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);  // finish_all_anims hid it; fade it out over Pumpkin
  lv_obj_clear_flag(home, LV_OBJ_FLAG_HIDDEN);
  update_face();
  if (!anim) {
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, o);
  lv_anim_set_exec_cb(&a, opa_anim_cb);
  lv_anim_set_values(&a, 255, 0);
  lv_anim_set_time(&a, 150);
  lv_anim_set_ready_cb(&a, ov_closed_cb);
  lv_anim_start(&a);
}

// ======================================================================
// Scene wheel: press and hold Pumpkin
// ======================================================================

#define WHEEL_R 212       // outer edge; centreline r 176
#define WHEEL_W 72
#define WHEEL_MID 176
#define WHEEL_DEAD_R 110  // let go inside this to cancel
#define SEG_N 5
static const struct { const char *name, *icon; } SEG[SEG_N] = {
    {"Movie", ICON_PLAY}, {"Chill", ICON_SPARKLE}, {"Focus", ICON_LIGHTBULB}, {"Sleep", ICON_BEDTIME},
    {"All off", ICON_POWER}};
static lv_obj_t *wheel, *wheel_seg[SEG_N], *wheel_hint;
static int s_hover = -1;
static bool s_wheel_open;

static HbAction s_actions[HB_MAX_ACTIONS];
static int s_action_count;
static char s_scene_running[48];  // action id whose result gets a toast

static void wheel_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  const lv_point_t c = {(lv_coord_t)(o->coords.x1 + CX), (lv_coord_t)(o->coords.y1 + CY)};
  for (int i = 0; i < SEG_N; i++) {
    const int mid = i * 360 / SEG_N - 90;  // compass 72*i, top first
    fast_ring_draw(ctx, c, WHEEL_R, WHEEL_W, mid - 33, mid + 33, i == s_hover ? C_ORANGE : lv_color_hex(0x262226),
                   LV_OPA_COVER, false);
  }
}

static void wheel_render() {
  for (int i = 0; i < SEG_N; i++) {
    const lv_color_t c = i == s_hover ? C_INK : C_TEXT;
    lv_obj_set_style_text_color(lv_obj_get_child(wheel_seg[i], 0), i == s_hover ? C_INK : C_ORANGE, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(wheel_seg[i], 1), c, 0);
  }
  if (s_hover < 0) lv_label_set_text(wheel_hint, "Slide to a scene");
  else lv_label_set_text_fmt(wheel_hint, "Let go: %s", SEG[s_hover].name);
}

static void wheel_open() {
  if (s_wheel_open) return;
  s_wheel_open = true;
  s_hover = -1;
  cat_set_dim(77);  // Pumpkin at 30%
  face_look(true, 0, 0);
  wheel_render();
  lv_obj_clear_flag(wheel, LV_OBJ_FLAG_HIDDEN);
  if (!s_action_count) hb_load_actions();
}

static void wheel_close() {
  if (!s_wheel_open) return;
  s_wheel_open = false;
  lv_obj_add_flag(wheel, LV_OBJ_FLAG_HIDDEN);
  cat_set_dim(255);
  face_look(false);
}

static void wheel_hover_at(lv_point_t p) {
  const float dx = p.x - CX, dy = p.y - CY;
  int h = -1;
  if (dist(dx, dy) >= WHEEL_DEAD_R) h = (int)((compass(dx, dy) + 36) / 72) % SEG_N;
  if (h == s_hover) return;
  s_hover = h;
  if (h >= 0) {
    const float a = h * 72 * 0.0174533f;
    face_look(true, sinf(a) * 0.9f, -cosf(a) * 0.9f);
  } else {
    face_look(true, 0, 0);
  }
  wheel_render();
  lv_obj_invalidate(wheel);
}

static const HbAction *find_action(const char *const *words) {
  for (; *words; words++)
    for (int i = 0; i < s_action_count; i++)
      if (strcasestr(s_actions[i].name, *words) || strcasestr(s_actions[i].id, *words)) return &s_actions[i];
  return nullptr;
}

// Every light to pct (0 = off). Returns how many were changed.
static int set_all_lights(int pct) {
  int n = 0;
  for (int i = 0; i < s_view.entity_count; i++) {
    HbEntity &e = s_view.entities[i];
    if (e.kind != EntityKind::Light) continue;
    if (pct == 0) {
      if (!e.on) continue;
      command_brightness(e, 0);
    } else {
      command_brightness(e, LV_MAX(1, (pct * e.bmax + 50) / 100));
    }
    n++;
  }
  return n;
}

static void run_scene(int i) {
  static const char *const W_MOVIE[] = {"movie", "cinema", nullptr};
  static const char *const W_CHILL[] = {"chill", "relax", "evening", nullptr};
  static const char *const W_FOCUS[] = {"focus", nullptr};
  static const char *const W_SLEEP[] = {"good night", "goodnight", "sleep", "bedtime", nullptr};
  static const char *const W_OFF[] = {"all off", nullptr};
  static const char *const *const WORDS[SEG_N] = {W_MOVIE, W_CHILL, W_FOCUS, W_SLEEP, W_OFF};
  static const int LEVEL[SEG_N] = {10, 40, 100, 0, 0};
  char msg[64];
  const HbAction *a = find_action(WORDS[i]);
  if (a) {
    strlcpy(s_scene_running, a->id, sizeof s_scene_running);
    hb_run_action(*a);
    snprintf(msg, sizeof msg, "Running %s", a->name);
    show_toast(msg, true, SEG[i].icon);
    UI_LOG("[ui] scene %s -> HomeBot action %s\n", SEG[i].name, a->id);
    return;
  }
  // No saved scene or skill for it: set the lights directly.
  int n = set_all_lights(LEVEL[i]);
  if (i == 4) {  // All off: plugs too; the purifier stays on (same as the old Devices page)
    for (int k = 0; k < s_view.entity_count; k++) {
      HbEntity &e = s_view.entities[k];
      if (e.kind != EntityKind::Switch || !e.on) continue;
      command_power(e, false);
      n++;
    }
  }
  if (i == 3) face_on_goodnight();
  if (LEVEL[i] > 0) snprintf(msg, sizeof msg, "%s \xC2\xB7 lights %d%%", SEG[i].name, LEVEL[i]);
  else snprintf(msg, sizeof msg, n ? "%s \xC2\xB7 turning off" : "%s \xC2\xB7 already off", SEG[i].name);
  show_toast(msg, true, SEG[i].icon);
  UI_LOG("[ui] scene %s: %d devices set directly\n", SEG[i].name, n);
}

static void build_wheel() {
  wheel = mk_blank(home);
  lv_obj_set_size(wheel, SCR, SCR);
  lv_obj_clear_flag(wheel, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(wheel, wheel_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  for (int i = 0; i < SEG_N; i++) {
    lv_obj_t *col = mk_blank(wheel);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);
    mk_label(col, SEG[i].icon, I_S, C_ORANGE);
    mk_label(col, SEG[i].name, F_S, C_TEXT);
    const float a = i * 72 * 0.0174533f;
    lv_obj_align(col, LV_ALIGN_CENTER, (lv_coord_t)lroundf(WHEEL_MID * sinf(a)),
                 (lv_coord_t)lroundf(-WHEEL_MID * cosf(a)));
    wheel_seg[i] = col;
  }
  wheel_hint = mk_label(wheel, "", F_S, C_TEXT);
  lv_obj_set_style_bg_color(wheel_hint, lv_color_hex(0x221E22), 0);
  lv_obj_set_style_bg_opa(wheel_hint, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(wheel_hint, 14, 0);
  lv_obj_set_style_pad_hor(wheel_hint, 12, 0);
  lv_obj_set_style_pad_ver(wheel_hint, 5, 0);
  lv_obj_align(wheel_hint, LV_ALIGN_CENTER, 0, CAT_DY + 4);
  lv_obj_add_flag(wheel, LV_OBJ_FLAG_HIDDEN);
}

// ======================================================================
// Gestures: one hook on the touch driver sees every sample first
// ======================================================================

static lv_indev_t *s_indev;
static void (*s_orig_read)(lv_indev_drv_t *, lv_indev_data_t *);

static struct {
  bool down;
  lv_point_t p0, p;
  uint32_t t0;
  int screen0;   // screen when the finger went down; -1 = movie mode (it handles its own touches)
  bool moved, swipe, dial, wheel;
} T;

// Taps on the rim open the arc's overlay.
static int collar_hit(lv_point_t p) {
  const float dx = p.x - CX, dy = p.y - CY;
  if (dist(dx, dy) < 186) return UI_HOME;
  const float a = compass(dx, dy);
  if (a >= 315 || a < 45) return UI_CLOCK;
  if (a < 135) return UI_MUSIC;
  if (a < 225) return UI_MAC;
  return UI_LIGHTS;
}

static void open_from_home(int s) {
  switch (s) {
    case UI_LIGHTS: open_screen(s, -70, 0, true); break;
    case UI_MUSIC: open_screen(s, 70, 0, true); break;
    case UI_MAC: open_screen(s, 0, 70, true); break;
    case UI_CLOCK: open_screen(s, 0, -70, true); break;
    case UI_CREW: open_screen(s, 0, 70, true); break;
    case UI_PET: open_screen(s, 0, -70, true); break;
    case UI_TILES: open_screen(s, 70, 0, true); break;
    default: break;
  }
}

static void touch_hook(lv_indev_drv_t *drv, lv_indev_data_t *data) {
  s_orig_read(drv, data);
  const bool down = data->state == LV_INDEV_STATE_PRESSED;
  const lv_point_t p = data->point;
  const uint32_t now = lv_tick_get();
  if (down && !T.down) {  // finger down
    T = {};
    T.down = true;
    T.p0 = T.p = p;
    T.t0 = now;
    T.screen0 = movie_active() ? -1 : s_screen;
    T.dial = (T.screen0 == UI_MUSIC && dial_grab(md_dial, p.x - CX, p.y - CY));
    s_last_touch = now;
    return;
  }
  if (down) {  // moving or holding
    T.p = p;
    s_last_touch = now;
    if (T.screen0 < 0) return;
    const float d = dist(p.x - T.p0.x, p.y - T.p0.y);
    if (d > TAP_SLOP_PX) T.moved = true;
    if (T.wheel) {
      wheel_hover_at(p);
    } else if (T.screen0 == UI_HOME && !T.moved && !T.swipe && now - T.t0 >= HOLD_MS) {
      T.wheel = true;
      wheel_open();
    } else if (!T.swipe && !T.dial && d > SWIPE_PX) {
      T.swipe = true;
      if (s_indev) lv_indev_wait_release(s_indev);  // whatever was pressed gets PRESS_LOST, not a click
    }
    return;
  }
  if (!T.down) return;
  T.down = false;  // finger up
  if (board_touch_take_cancel()) {  // the panel stopped answering mid-touch: do nothing
    if (T.wheel) wheel_close();
    if (s_indev) lv_indev_wait_release(s_indev);
    return;
  }
  if (T.screen0 < 0) return;
  if (T.wheel) {
    const int h = s_hover;
    wheel_close();
    if (h >= 0) run_scene(h);
    return;
  }
  const int dx = T.p.x - T.p0.x, dy = T.p.y - T.p0.y;
  if (T.swipe) {
    if (T.screen0 == UI_MAC) {
      if (abs(dx) >= abs(dy)) {
        if (dx < 0) {
          watch_tiles_goto(0);
          open_from_home(UI_TILES);  // SWIPE RIGHT -> Tile Carousel (Room, Pulse, Git, Macros, + Store)
        } else {
          open_from_home(UI_MUSIC);  // SWIPE LEFT -> Media + Pixel Equalizer
        }
      } else {
        open_from_home(dy < 0 ? UI_CREW : UI_PET);  // UP -> Crew, DOWN -> Pixel Pet
      }
    } else if (T.screen0 == UI_TILES) {
      if (abs(dx) >= abs(dy)) {
        if (dx < 0) watch_tiles_next();
        else if (!watch_tiles_prev()) open_screen(UI_MAC, 0, 0, false);
      } else {
        open_screen(UI_MAC, 0, 0, false);
      }
    } else if (T.screen0 != UI_HOME) {
      open_screen(UI_MAC, 0, 0, false);
    } else if (abs(dx) >= abs(dy)) {
      open_from_home(dx > 0 ? UI_LIGHTS : UI_MUSIC);
    } else {
      open_from_home(dy < 0 ? UI_MAC : UI_CLOCK);
    }
    return;
  }
  if (T.screen0 == UI_HOME && s_screen == UI_HOME && !T.moved && now - T.t0 < HOLD_MS) {
    const int s = collar_hit(T.p0);
    if (s != UI_HOME) open_from_home(s);
    else face_tap();
  }
}

// ======================================================================
// Screen power and the IMU
// ======================================================================

#ifndef IMU_FACE_UP_Z
#define IMU_FACE_UP_Z -1.0f  // measured on the board: flat, screen up, z = -1 g
#endif
static bool s_face_down_off = false;

static void imu_tick(bool screen_off) {
  static float px, py, pz;
  static bool have_prev = false;
  static uint32_t face_down_since = 0;
  float x, y, z;
  if (!imu_read(&x, &y, &z)) return;
  float jolt = fabsf(x - px) + fabsf(y - py) + fabsf(z - pz);
  px = x, py = y, pz = z;
  if (!have_prev) {
    have_prev = true;
    return;
  }
  if (!screen_off) face_imu(x, y, z, jolt);
  bool face_down = z * IMU_FACE_UP_Z < -0.75f;
  uint32_t now = lv_tick_get();
  if (face_down) {
    if (!face_down_since) {
      face_down_since = now ? now : 1;
      face_on_face_down();
    }
    if (!s_face_down_off && now - face_down_since > 800) s_face_down_off = true;
  } else {
    if (face_down_since && !s_face_down_off) face_on_wake();
    face_down_since = 0;
    if (s_face_down_off) {
      s_face_down_off = false;
      lv_disp_trig_activity(nullptr);
    } else if (screen_off && jolt > 0.35f) {
      lv_disp_trig_activity(nullptr);
    }
  }
}

static void power_tick_cb(lv_timer_t *) {
  imu_tick(s_bright_level == 0);
  const uint32_t idle = lv_disp_get_inactive_time(nullptr);
  if (s_screen != UI_MAC && s_screen != UI_HOME && !T.down && lv_tick_elaps(s_last_touch) > OVERLAY_RETURN_MS) open_screen(UI_MAC, 0, 0, false);
  apply_brightness(target_brightness(idle));
}

bool ui_is_awake() { return s_awake; }

static void clock_tick_cb(lv_timer_t *) {
  time_t now = time(nullptr);
  if (now < 1700000000) return;  // NTP not synced yet
  struct tm tm;
  localtime_r(&now, &tm);
  char buf[8];
  strftime(buf, sizeof buf, "%H:%M", &tm);
  if (strcmp(buf, lv_label_get_text(home_time))) lv_label_set_text(home_time, buf);
  if (s_screen == UI_PET) {
    watch_pet_tick();
    return;
  }
  if (s_screen == UI_MUSIC) {
    HbMedia *mm = media_sel();
    watch_eq_tick(mm && !strcmp(mm->state, "playing"));
    return;
  }
  if (s_screen == UI_CREW && cr_canvas) {
    cr_step_tick++;
    render_crew();
  }
  if (s_screen == UI_CLOCK && act_cat) {
    act_tick++;
    lv_obj_invalidate(act_cat);
  }
  if (s_screen == UI_LIGHTS) render_room_pixel();
}

// ======================================================================
// Public
// ======================================================================

static void render_all() {
  render_collar();
  if (s_screen != UI_HOME) render_screen(s_screen);
}

void ui_on_status(const char *text, bool online) {
  face_on_status(text, online);
  lv_obj_set_style_text_color(home_time, online ? C_MUTED : C_RED, 0);
  if (online && !s_online) hb_load_actions();  // the scene wheel maps to these
  s_online = online;
}

void ui_on_snapshot(const HbSnapshot &snap) {
  face_on_snapshot(snap);
  static bool have = false, prev_door = false, prev_print = false;
  const bool door = snap.door_known && snap.door_open;
  s_server = snap;
  compose_view();
  const bool printing = printer_active();
  if (have && door && !prev_door) {
    strlcpy(s_event, "Door opened", sizeof s_event);
    s_event_at = time(nullptr);
    s_event_new = true;
  } else if (have && prev_print && !printing && s_view.printer_progress >= 99) {
    strlcpy(s_event, "Print finished", sizeof s_event);
    s_event_at = time(nullptr);
    s_event_new = true;
  }
  have = true, prev_door = door, prev_print = printing;
  render_all();
}

void ui_on_sys(const MacStats &m) {
  s_mac = m;
  s_mac_hot_n = m.cpu >= MAC_HOT_CPU ? (uint8_t)LV_MIN(s_mac_hot_n + 1, 200) : 0;
  face_set_mac_hot(mac_hot());
  apply_brightness(target_brightness(lv_disp_get_inactive_time(nullptr)));
  render_collar();
  if (s_screen == UI_MAC) {
    render_mac();
    if (hero_open) hero_update_text();
  }
}

void ui_on_context(const ContextState &ctx) {
  s_ctx = ctx;
  if (s_screen == UI_HOME) open_screen(UI_MAC, 0, 70, false);
  if (mac_chonk) lv_obj_invalidate(mac_chonk);
  if (hero_cat) lv_obj_invalidate(hero_cat);
  if (hero_open) hero_update_text();
}

void ui_on_agents(const AgentsState &ag) {
  s_agents = ag;
  refresh_agent_dots();
  if (mac_chonk) lv_obj_invalidate(mac_chonk);
  if (hero_open) hero_update_text();
  if (s_screen == UI_CREW) render_crew();
}

void ui_on_event(const PopinEvent &ev) {
  uint32_t col = s_ctx.accent ? s_ctx.accent : 0xe07a5f;
  chonk_popin_show(ev, col);
}

void ui_on_tiles_meta(int count) {
  watch_tiles_set_meta(count);
}

void ui_on_tile(const TileData &tile) {
  watch_tiles_upsert(tile);
}

void ui_on_control_done(const char *entity_id, bool ok) {
  Pending *p = pend_find(entity_id, false);
  if (p && p->inflight) p->inflight--;
  if (ok) {
    if (p) p->until = lv_tick_get() + SETTLE_MS;
    return;
  }
  if (p) p->id[0] = 0;
  compose_view();
  render_all();
  HbEntity *e = view_entity(entity_id);
  char msg[48];
  snprintf(msg, sizeof msg, "Couldn't reach %s", e ? e->name : "device");
  show_toast(msg, false);
}

void ui_on_actions(const HbAction *actions, int count) {
  s_action_count = LV_MIN(count, HB_MAX_ACTIONS);
  for (int i = 0; i < s_action_count; i++) s_actions[i] = actions[i];
}

void ui_on_action_done(const char *action_id, bool ok) {
  for (int i = 0; i < s_action_count; i++) {
    if (strcmp(s_actions[i].id, action_id)) continue;
    if (!strcmp(s_scene_running, action_id)) {
      char msg[48];
      snprintf(msg, sizeof msg, ok ? "%s done" : "%s failed", s_actions[i].name);
      show_toast(msg, ok);
      s_scene_running[0] = 0;
    }
    if (ok && (strcasestr(s_actions[i].name, "night") || strcasestr(action_id, "night"))) face_on_goodnight();
  }
}

void ui_on_chat_reply(const char *text, bool ok) {
  if (ok) face_say(text);
}

void ui_bench_goto(int s) {
  if (s <= UI_HOME) close_to_home(true);
  else open_screen(s, 0, 70, true);
}
void ui_bench_goto_now(int s) {
  if (s <= UI_HOME) close_to_home(false);
  else open_screen(s, 0, 0, false);
}
lv_obj_t *ui_bench_tile(int s) { return s <= UI_HOME || s >= UI_SCREEN_COUNT ? home : ov[s]; }

void ui_debug_wheel(int hover) {
  if (hover == -2) {
    wheel_close();
    return;
  }
  wheel_open();
  if (hover >= 0) {
    const float a = hover * 72 * 0.0174533f;
    wheel_hover_at({(lv_coord_t)(CX + 176 * sinf(a)), (lv_coord_t)(CY - 176 * cosf(a))});
  }
}

void ui_init() {
  init_styles();
  lv_obj_t *scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, C_BG, 0);
  lv_obj_set_style_text_font(scr, F_M, 0);
  lv_obj_set_style_text_color(scr, C_TEXT, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  build_home(scr);
  build_wheel();
  for (int i = 1; i < UI_SCREEN_COUNT; i++) ov[i] = mk_overlay(scr);
  build_room_pixel(ov[UI_LIGHTS]);  // Pixel Radial Quadrant Arcs (Variation A)
  build_music(ov[UI_MUSIC]);
  watch_eq_build(ov[UI_MUSIC]);     // 28-bar radial LED Pixel Equalizer on Media
  build_mac(ov[UI_MAC]);
  build_action_wheel(ov[UI_CLOCK]); // Legacy compat
  build_crew(ov[UI_CREW]);          // Pixel Claude + Gemini Split Arc + Rows
  watch_pet_build(ov[UI_PET]);      // Interactive Pixel Pet / Desk Buddy (SWIPE DOWN)
  watch_tiles_build(ov[UI_TILES]);  // Dynamic Galaxy Watch-style Tile Carousel + Store (SWIPE RIGHT)
  watch_tiles_set_room(s_view.temperature, s_view.humidity, s_view.pm25, tile_room_scene_cb);

  movie_build(scr, home, CAT_DY);  // above the screens, below the toast
  movie_set_on_change([] {
    if (movie_active()) {
      wheel_close();
      close_to_home(false);
    }
    update_face();
  });
  build_toast();
  chonk_popin_init();
  render_all();
  render_mac();
  open_screen(UI_MAC, 0, 0, false);  // UI v2: boot straight to Mac Orbit + Stepped Chonk Cat

  s_indev = lv_indev_get_next(nullptr);
  if (s_indev && s_indev->driver && s_indev->driver->read_cb != touch_hook) {
    s_orig_read = s_indev->driver->read_cb;
    s_indev->driver->read_cb = touch_hook;
  }

  lv_timer_t *clock = lv_timer_create(clock_tick_cb, 1000, nullptr);
  lv_timer_ready(clock);
  lv_timer_create(power_tick_cb, 100, nullptr);

#if !HB_HAS_SECRETS
  ui_on_status("No secrets.h", false);
#endif
}
