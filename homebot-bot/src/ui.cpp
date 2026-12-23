// HomeBot Bot round UI (v5): Pumpkin is the home screen.
//
//   HOME      Pumpkin, the clock at the top, and a "collar" of thin arcs on the rim that
//             light up for what's going on: lights (left), music (right), Mac health
//             (bottom), a new event (top).
//   swipes    from Home: right = Lights & air, left = Music, up = Mac rings, down = Clock.
//             On an overlay any swipe goes back to Pumpkin, and so does 12 s without a touch.
//             Tapping a collar arc opens its overlay too.
//   tap       pet Pumpkin.
//   (v2: the scene wheel, Room card and action wheel are gone: the Home controls stack, swipe
//   down from home, drives each light / plug / the purifier directly.)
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
#include "voice_face.h"
#include "provision.h"
#include "hold_confirm.h"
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
#include "flick.h"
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
#define C_ORANGE   lv_color_hex(0xF2994A)   // Pumpkin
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
// How long a card stays up without a touch: see overlay_dwell_ms() (HB_FACE_RETURN_MS for static
// cards, HB_LIVE_RETURN_MS while Music plays or an agent is busy). Was a flat 12 s, which yanked the
// user off Music mid-song.
#define LEGACY_HOME_RETURN_MS 3000  // the v1 Pumpkin home only shows during/after movie mode
// Overlays switch in one frame. A fade (style opacity over the whole screen) measured ~100 ms
// per frame on the board, i.e. 2-3 choppy frames, slower than just showing the screen (~50 ms).
#define OVERLAY_ANIM 0
#define SWIPE_PX 40               // past this a touch is a swipe (it never becomes a click)
#define SWIPE_EXIT_PX 72          // ...but leaving a card needs a deliberate swipe (~5.6 mm), not a wobble
#define ACTION_DEAD_R 120         // full-screen action dials ignore taps inside this radius (the info centre)
#define TAP_SLOP_PX 12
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

static int s_night_override = -1;  // emulator: "night on|off"
void ui_set_night_override(int v) { s_night_override = v; }

static bool night_now() {
  if (s_night_override >= 0) return s_night_override;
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
static MacStats s_mac = {-1, -1, -1, -1, -1};  // bright -1: DEFAULT_BRIGHT until the hub reports one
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
  if (hb_metered_only(e)) return;  // shown, never switched (HB_METERED_ONLY)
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
  if (hb_metered_only(e)) return;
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
  if (hb_metered_only(e)) return;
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
// Home controls (SWIPE DOWN from home): a vertical stack of cards built from the HomeBot entities,
// the things you act on first: one card per light, then plugs, then air. Inside the stack, swipe
// down for the next card and up for the previous one (up on the first card goes home). No scenes:
// every card drives one device directly.
//   light card   drag the ring for brightness, tap the bulb to switch it on / off
//   plugs cards  3 switches each; press and hold a row to switch it (plugs power real things)
//   air card     PM2.5, temperature, humidity; tap the mode pill to cycle the purifier
// ======================================================================

enum CtlKind : uint8_t { CTL_LIGHT, CTL_PLUGS, CTL_AIR };
#define CTL_MAX (HB_MAX_ENTITIES + 2)
#define PLUG_ROWS 3  // 7 mm rows: three fit the round screen under the title
static struct { CtlKind kind; char id[48]; uint8_t off; } s_ctl[CTL_MAX];
static int s_ctl_n, s_ctl_page;
static lv_obj_t *ctl_light, *ctl_plugs, *ctl_air, *ctl_title, *ctl_kind, *ctl_dots, *ctl_empty;
static Dial lt_dial;
static lv_obj_t *lt_bulb, *lt_bulb_icon, *lt_color;
static void lt_color_cb(lv_event_t *);
static BigNum lt_num;
static char lt_sel[48] = "";
static lv_obj_t *pl_row[PLUG_ROWS], *pl_name[PLUG_ROWS], *pl_state[PLUG_ROWS], *pl_icon[PLUG_ROWS];
static char pl_id[PLUG_ROWS][48];
static lv_obj_t *air_pm, *air_word, *air_env, *air_mode, *air_mode_text;
static const char *FAN_MODES[] = {"auto", "silent", "favorite"};

static void render_controls();

static HbEntity *entity_by_id(const char *id) {
  for (int i = 0; i < s_view.entity_count; i++)
    if (!strcmp(s_view.entities[i].id, id)) return &s_view.entities[i];
  return nullptr;
}

static HbEntity *current_light() {
  if (s_ctl_page < s_ctl_n && s_ctl[s_ctl_page].kind == CTL_LIGHT) return entity_by_id(s_ctl[s_ctl_page].id);
  return nullptr;
}

static bool ctl_on_light() { return s_ctl_page < s_ctl_n && s_ctl[s_ctl_page].kind == CTL_LIGHT; }

// Cards from the snapshot: lights first (most used), then plugs, then air.
static void ctl_rebuild_pages() {
  char keep[48] = "";
  if (s_ctl_page < s_ctl_n) strlcpy(keep, s_ctl[s_ctl_page].id, sizeof keep);
  const CtlKind keep_kind = s_ctl_page < s_ctl_n ? s_ctl[s_ctl_page].kind : CTL_LIGHT;
  s_ctl_n = 0;
  int plugs = 0;
  for (int i = 0; i < s_view.entity_count && s_ctl_n < CTL_MAX - 1; i++) {
    const HbEntity &e = s_view.entities[i];
    if (e.kind == EntityKind::Light) {
      s_ctl[s_ctl_n].kind = CTL_LIGHT, s_ctl[s_ctl_n].off = 0;
      strlcpy(s_ctl[s_ctl_n].id, e.id, sizeof s_ctl[0].id);
      s_ctl_n++;
    } else if (e.kind == EntityKind::Switch) {
      plugs++;
    }
  }
  for (int o = 0; o < plugs && s_ctl_n < CTL_MAX - 1; o += PLUG_ROWS) {
    s_ctl[s_ctl_n].kind = CTL_PLUGS, s_ctl[s_ctl_n].off = o;
    snprintf(s_ctl[s_ctl_n].id, sizeof s_ctl[0].id, "plugs%d", o);
    s_ctl_n++;
  }
  if (s_ctl_n < CTL_MAX && (purifier() || s_view.pm25 >= 0 || !isnan(s_view.temperature)))
    s_ctl[s_ctl_n].kind = CTL_AIR, s_ctl[s_ctl_n].off = 0, strlcpy(s_ctl[s_ctl_n].id, "air", sizeof s_ctl[0].id), s_ctl_n++;
  // stay on the same card when the list changes under the finger (a light appears, a plug goes)
  for (int i = 0; i < s_ctl_n; i++)
    if (s_ctl[i].kind == keep_kind && !strcmp(s_ctl[i].id, keep)) s_ctl_page = i;
  if (s_ctl_page >= s_ctl_n) s_ctl_page = s_ctl_n ? s_ctl_n - 1 : 0;
}

static void ctl_dots_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_area_t a;
  lv_obj_get_coords(lv_event_get_target(e), &a);
  const float cx = (a.x1 + a.x2) / 2.0f, y0 = (a.y1 + a.y2) / 2.0f - (s_ctl_n - 1) * 7.0f;
  for (int i = 0; i < s_ctl_n; i++)
    fast_ring_disc(ctx, cx, y0 + i * 14, i == s_ctl_page ? 4.5f : 3.0f, i == s_ctl_page ? C_TEXT : C_DIM, LV_OPA_COVER);
}

static void lt_show_value(int pct, bool on) {
  if (on) bignum_set(lt_num, pct, "%", C_TEXT);
  else bignum_word(lt_num, "Off", C_MUTED);
  lv_obj_set_style_bg_color(lt_bulb, on ? C_AMBER : C_CARD, 0);
  lv_obj_set_style_text_color(lt_bulb_icon, on ? C_INK : C_MUTED, 0);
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

static HbEntity *plug_at(int row) { return pl_id[row][0] ? entity_by_id(pl_id[row]) : nullptr; }
static void pl_fire(int row) {
  HbEntity *e = plug_at(row);
  if (e) command_power(*e, !e->on);
}
static void pl_event_cb(lv_event_t *e) {
  const int row = (int)(intptr_t)lv_event_get_user_data(e);
  if (lv_event_get_code(e) != LV_EVENT_PRESSED) return hold_confirm_event(e);
  HbEntity *p = plug_at(row);
  if (!p || hb_metered_only(*p)) return;  // metered-only: a read-out, no hold, no hint
  lv_point_t pt;
  lv_indev_get_point(lv_indev_get_act(), &pt);
  char label[24];  // "DESK OFF": which plug, and what will happen
  snprintf(label, sizeof label, "%.18s %s", p->name, p->on ? "OFF" : "ON");
  for (char *c = label; *c; c++) *c = toupper(*c);
  hold_confirm_press(pt, p->on ? 0xD8D2CC : 0xFFB547, label, pl_fire, row);  // off: light grey, on: amber
}

static void air_mode_cb(lv_event_t *) {
  HbEntity *f = purifier();
  if (!f) return;
  int next = 0;
  if (f->on)
    for (int m = 0; m < 3; m++)
      if (!strcmp(f->mode, FAN_MODES[m])) next = (m + 1) % 3;
  command_mode(*f, FAN_MODES[next]);
}

static void render_controls() {
  if (!ctl_light) return;
  ctl_rebuild_pages();
  lv_obj_add_flag(ctl_light, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(ctl_plugs, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(ctl_air, LV_OBJ_FLAG_HIDDEN);
  lv_obj_invalidate(ctl_dots);
  if (!s_ctl_n) {
    lv_obj_clear_flag(ctl_empty, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(ctl_title, "");
    lv_label_set_text(ctl_kind, "");
    return;
  }
  lv_obj_add_flag(ctl_empty, LV_OBJ_FLAG_HIDDEN);
  switch (s_ctl[s_ctl_page].kind) {
    case CTL_LIGHT: {
      HbEntity *l = current_light();
      lv_obj_clear_flag(ctl_light, LV_OBJ_FLAG_HIDDEN);
      lv_label_set_text(ctl_title, l ? l->name : "");
      lv_label_set_text(ctl_kind, "LIGHT");
      lv_obj_set_style_text_color(ctl_kind, C_AMBER, 0);
      if (l && l->caps) lv_obj_clear_flag(lt_color, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(lt_color, LV_OBJ_FLAG_HIDDEN);
      if (l && !lt_dial.dragging) {
        const int pct = pct_of(*l);
        dial_set(lt_dial, pct, l->on);
        lt_show_value(pct, l->on);
      }
      break;
    }
    case CTL_PLUGS: {
      lv_obj_clear_flag(ctl_plugs, LV_OBJ_FLAG_HIDDEN);
      lv_label_set_text(ctl_title, "Plugs");
      int row = 0, skip = s_ctl[s_ctl_page].off, switchable = 0;
      for (int i = 0; i < s_view.entity_count && row < PLUG_ROWS; i++) {
        const HbEntity &e = s_view.entities[i];
        if (e.kind != EntityKind::Switch || skip-- > 0) continue;
        strlcpy(pl_id[row], e.id, sizeof pl_id[0]);
        lv_label_set_text(pl_name[row], e.name);
        char st[16];
        if (e.on && !isnan(e.power)) snprintf(st, sizeof st, "%.0f W", e.power);
        else snprintf(st, sizeof st, "%s", e.on ? "On" : "Off");
        lv_label_set_text(pl_state[row], st);
        // metered-only (desk, workstation): a power read-out with a bolt, no border, not pressable
        const bool ro = hb_metered_only(e);
        switchable += !ro;
        lv_label_set_text(pl_icon[row], ro ? ICON_BOLT : ICON_OUTLET);
        lv_obj_set_style_text_color(pl_icon[row], ro ? C_RAM : C_MUTED, 0);
        lv_obj_set_style_text_color(pl_state[row], ro ? C_TEXT : e.on ? C_AMBER : C_MUTED, 0);
        lv_obj_set_style_border_color(pl_row[row], ro ? C_CARD : e.on ? C_AMBER : C_CARD_HI, 0);
        if (ro) lv_obj_clear_flag(pl_row[row], LV_OBJ_FLAG_CLICKABLE);
        else lv_obj_add_flag(pl_row[row], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(pl_row[row], LV_OBJ_FLAG_HIDDEN);
        row++;
      }
      for (; row < PLUG_ROWS; row++) pl_id[row][0] = 0, lv_obj_add_flag(pl_row[row], LV_OBJ_FLAG_HIDDEN);
      lv_label_set_text(ctl_kind, switchable ? "HOLD TO SWITCH" : "POWER");
      lv_obj_set_style_text_color(ctl_kind, switchable ? C_MUTED : C_RAM, 0);
      break;
    }
    case CTL_AIR: {
      lv_obj_clear_flag(ctl_air, LV_OBJ_FLAG_HIDDEN);
      lv_label_set_text(ctl_title, "Air");
      lv_label_set_text(ctl_kind, "ROOM");
      lv_obj_set_style_text_color(ctl_kind, C_AIR, 0);
      char b[40];
      if (s_view.pm25 >= 0) snprintf(b, sizeof b, "%d", s_view.pm25);
      else snprintf(b, sizeof b, "--");
      lv_label_set_text(air_pm, b);
      const int pm = s_view.pm25;
      lv_label_set_text(air_word, pm < 0 ? "PM2.5" : pm <= 12 ? "PM2.5 \xC2\xB7 GOOD" : pm <= 35 ? "PM2.5 \xC2\xB7 OK" : "PM2.5 \xC2\xB7 POOR");
      lv_obj_set_style_text_color(air_pm, pm < 0 ? C_MUTED : pm <= 12 ? C_GREEN : pm <= 35 ? C_RAM : C_RED, 0);
      if (!isnan(s_view.temperature) && !isnan(s_view.humidity))
        snprintf(b, sizeof b, "%.0f\xC2\xB0  \xC2\xB7  %.0f%%", s_view.temperature, s_view.humidity);
      else if (!isnan(s_view.temperature)) snprintf(b, sizeof b, "%.0f\xC2\xB0", s_view.temperature);
      else b[0] = 0;
      lv_label_set_text(air_env, b);
      HbEntity *f = purifier();
      if (!f) {
        lv_obj_add_flag(air_mode, LV_OBJ_FLAG_HIDDEN);
      } else {
        lv_obj_clear_flag(air_mode, LV_OBJ_FLAG_HIDDEN);
        char mode[12];
        strlcpy(mode, f->mode[0] ? f->mode : "auto", sizeof mode);
        mode[0] = toupper(mode[0]);
        lv_label_set_text_fmt(air_mode_text, "Purifier \xC2\xB7 %s", f->on ? mode : "Off");
      }
      break;
    }
  }
}

static void controls_goto(int i) {
  s_ctl_page = LV_CLAMP(0, i, s_ctl_n ? s_ctl_n - 1 : 0);
  hold_confirm_cancel();
  render_controls();
}
static bool controls_next() {
  if (s_ctl_page + 1 >= s_ctl_n) return false;
  controls_goto(s_ctl_page + 1);
  return true;
}
static bool controls_prev() {
  if (s_ctl_page == 0) return false;
  controls_goto(s_ctl_page - 1);
  return true;
}

static void build_controls(lv_obj_t *t) {
  ctl_kind = mk_label(t, "", F_S, C_AMBER);
  lv_obj_set_style_text_letter_space(ctl_kind, 2, 0);
  lv_obj_align(ctl_kind, LV_ALIGN_CENTER, 0, -176);
  ctl_title = mk_label(t, "", F_L, C_TEXT);
  lv_obj_set_style_max_width(ctl_title, 280, 0);
  lv_label_set_long_mode(ctl_title, LV_LABEL_LONG_DOT);
  lv_obj_align(ctl_title, LV_ALIGN_CENTER, 0, -142);
  ctl_dots = mk_blank(t);
  lv_obj_set_size(ctl_dots, 16, CTL_MAX * 14);
  lv_obj_align(ctl_dots, LV_ALIGN_RIGHT_MID, -50, 0);  // inside the dial ring
  lv_obj_clear_flag(ctl_dots, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(ctl_dots, ctl_dots_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  ctl_empty = mk_label(t, "No HomeBot devices yet", F_M, C_MUTED);
  lv_obj_center(ctl_empty);

  // light: the same 300 degree dial as Music, bulb button below the number
  ctl_light = mk_blank(t);
  lv_obj_set_size(ctl_light, SCR, SCR);
  lv_obj_clear_flag(ctl_light, LV_OBJ_FLAG_CLICKABLE);
  dial_build(lt_dial, ctl_light, C_AMBER, lt_dial_cb);
  lt_num = mk_bignum(ctl_light, C_TEXT, -24);
  lt_bulb = mk_round_btn(ctl_light, 84, C_CARD, ICON_LIGHTBULB, I_M, C_MUTED, 0, 72, lt_bulb_cb);  // 6.5 mm
  lv_obj_set_ext_click_area(lt_bulb, 4);  // 92 px = 7.2 mm, edge to edge with the colour button
  // colour: opens the Lights colour app (only for bulbs HomeBot can tune), in the ring's gap
  lt_color = mk_round_btn(ctl_light, 72, C_CARD, ICON_TUNE, I_S, C_AMBER, 0, 164, lt_color_cb);
  lv_obj_set_ext_click_area(lt_color, 10);
  lt_bulb_icon = lv_obj_get_child(lt_bulb, 0);

  // plugs: big full-width rows (crew-row sized), hold to switch
  ctl_plugs = mk_blank(t);
  lv_obj_set_size(ctl_plugs, SCR, SCR);
  lv_obj_clear_flag(ctl_plugs, LV_OBJ_FLAG_CLICKABLE);
  for (int i = 0; i < PLUG_ROWS; i++) {
    lv_obj_t *r = mk_blank(ctl_plugs);
    lv_obj_set_size(r, 320, 90);  // 25 x 7 mm, 6 px apart (a hold confirms, so a near-miss is harmless)
    lv_obj_align(r, LV_ALIGN_CENTER, 0, -80 + i * 96);
    lv_obj_set_style_bg_color(r, C_CARD, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(r, 28, 0);
    lv_obj_set_style_border_width(r, 2, 0);
    lv_obj_set_style_border_color(r, C_CARD_HI, 0);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, pl_event_cb, LV_EVENT_ALL, (void *)(intptr_t)i);
    lv_obj_t *ic = mk_label(r, ICON_OUTLET, I_S, C_MUTED);
    lv_obj_align(ic, LV_ALIGN_LEFT_MID, 16, 0);
    pl_icon[i] = ic;
    pl_name[i] = mk_label(r, "", F_M, C_TEXT);
    lv_obj_set_style_max_width(pl_name[i], 180, 0);
    lv_label_set_long_mode(pl_name[i], LV_LABEL_LONG_DOT);
    lv_obj_align(pl_name[i], LV_ALIGN_LEFT_MID, 52, 0);
    pl_state[i] = mk_label(r, "", F_M, C_MUTED);
    lv_obj_align(pl_state[i], LV_ALIGN_RIGHT_MID, -18, 0);
    pl_row[i] = r;
  }

  // air: big PM2.5 number, temperature and humidity, the purifier's mode pill
  ctl_air = mk_blank(t);
  lv_obj_set_size(ctl_air, SCR, SCR);
  lv_obj_clear_flag(ctl_air, LV_OBJ_FLAG_CLICKABLE);
  air_pm = mk_label(ctl_air, "--", F_NUM, C_GREEN);
  lv_obj_align(air_pm, LV_ALIGN_CENTER, 0, -44);
  air_word = mk_label(ctl_air, "PM2.5", F_S, C_MUTED);
  lv_obj_set_style_text_letter_space(air_word, 2, 0);
  lv_obj_align(air_word, LV_ALIGN_CENTER, 0, 20);
  air_env = mk_label(ctl_air, "", F_M, C_TEXT);
  lv_obj_align(air_env, LV_ALIGN_CENTER, 0, 56);
  air_mode = mk_chip(ctl_air, ICON_AIR, C_AIR, "Purifier", &air_mode_text, air_mode_cb, nullptr);
  lv_obj_set_height(air_mode, 84);  // 6.5 mm + 6 px ext click = 7.5 mm
  lv_obj_set_style_radius(air_mode, 42, 0);
  lv_obj_set_style_pad_hor(air_mode, 24, 0);
  lv_obj_align(air_mode, LV_ALIGN_CENTER, 0, 128);
}

// ======================================================================
// Lights colour app (UI_COLOR): opened from a light card's palette button. One big glowing sphere
// per preset; swipe left / right to browse, tap the sphere to set the light, swipe up / down for
// the next colour-capable light. Whites for every tunable bulb, colours only where HomeBot can do
// RGB (WiZ yes, Tapo no), so the optimistic UI never shows a colour the bulb won't take.
// BOOT button or a swipe in from the left rim goes back to the light card.
// ======================================================================

static void open_screen(int s, int from_dx, int from_dy, bool anim);
struct ColorPreset { const char *name; int kelvin; uint32_t rgb; };  // kelvin 0 = colour
static const ColorPreset PRESETS[] = {
    {"Candle", 2200, 0xFF8A2A},  {"Warm white", 2700, 0xFFB061}, {"Soft white", 3500, 0xFFD39C},
    {"Neutral", 4500, 0xFFEACF}, {"Daylight", 6500, 0xDCE6FF},  {"Red", 0, 0xFF2A1A},
    {"Amber", 0, 0xFF8A00},      {"Pink", 0, 0xFF4FA3},         {"Purple", 0, 0x9B5CFF},
    {"Blue", 0, 0x2F6BFF},       {"Teal", 0, 0x00D1C1},         {"Green", 0, 0x2EE05A},
};
#define N_PRESETS (int)(sizeof PRESETS / sizeof PRESETS[0])
static int s_col_idx = 1;
static char s_col_light[48];
static lv_obj_t *col_sphere, *col_prev, *col_next, *col_name, *col_title, *col_hint;

static bool preset_ok(const HbEntity &l, int i) {
  return PRESETS[i].kelvin ? (l.caps & HB_CAP_TEMP) : (l.caps & HB_CAP_RGB);
}
static HbEntity *color_light() { return entity_by_id(s_col_light); }
static int preset_step(const HbEntity &l, int from, int step) {
  for (int k = 1; k <= N_PRESETS; k++) {
    const int i = ((from + step * k) % N_PRESETS + N_PRESETS) % N_PRESETS;
    if (preset_ok(l, i)) return i;
  }
  return from;
}

// A lit sphere: concentric discs from a dim rim to a bright highlight up and to the left.
static void sphere_draw(lv_draw_ctx_t *ctx, float cx, float cy, float r, uint32_t rgb, bool glow) {
  const lv_color_t base = lv_color_hex(rgb), dark = lv_color_mix(base, lv_color_black(), 90),
                   hi = lv_color_mix(lv_color_white(), base, 150);
  if (glow)
    for (int g = 3; g >= 1; g--) fast_ring_disc(ctx, cx, cy, r + g * 7, base, (lv_opa_t)(18 * (4 - g)));
  const int N = 14;
  for (int i = 0; i < N; i++) {
    const float t = (float)i / N;
    const float rr = r * (1.0f - 0.82f * t);
    const lv_color_t c = t < 0.5f ? lv_color_mix(base, dark, (uint8_t)(255 * t * 2)) : lv_color_mix(hi, base, (uint8_t)(255 * (t - 0.5f) * 2));
    fast_ring_disc(ctx, cx - r * 0.34f * t, cy - r * 0.34f * t, rr, c, LV_OPA_COVER);
  }
}

static void col_sphere_draw_cb(lv_event_t *e) {
  lv_obj_t *o = lv_event_get_target(e);
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  HbEntity *l = color_light();
  int i = s_col_idx;
  if (o == col_prev && l) i = preset_step(*l, s_col_idx, -1);
  if (o == col_next && l) i = preset_step(*l, s_col_idx, 1);
  const float r = (a.x2 - a.x1) / 2.0f - (o == col_sphere ? 22 : 0);
  sphere_draw(lv_event_get_draw_ctx(e), (a.x1 + a.x2) / 2.0f, (a.y1 + a.y2) / 2.0f, r, PRESETS[i].rgb, o == col_sphere);
}

static void render_color() {
  HbEntity *l = color_light();
  if (!l || !col_sphere) return;
  if (!preset_ok(*l, s_col_idx)) s_col_idx = preset_step(*l, s_col_idx, 1);
  const ColorPreset &p = PRESETS[s_col_idx];
  lv_label_set_text(col_title, l->name);
  if (p.kelvin) lv_label_set_text_fmt(col_name, "%s \xC2\xB7 %dK", p.name, p.kelvin);
  else lv_label_set_text(col_name, p.name);
  lv_obj_set_style_text_color(col_name, lv_color_hex(p.rgb), 0);
  int n = 0;
  for (int i = 0; i < N_PRESETS; i++) n += preset_ok(*l, i);
  lv_label_set_text(col_hint, n > 5 ? "TAP TO SET \xC2\xB7 COLOUR" : "TAP TO SET \xC2\xB7 WHITES");
  lv_obj_invalidate(col_sphere);
  lv_obj_invalidate(col_prev);
  lv_obj_invalidate(col_next);
}

static void color_open(HbEntity *l) {
  if (!l || !l->caps) return;
  strlcpy(s_col_light, l->id, sizeof s_col_light);
  // start on the preset nearest to what the bulb shows now
  if (l->kelvin > 0) {
    int best = 1, bd = 1 << 30;
    for (int i = 0; i < N_PRESETS; i++)
      if (PRESETS[i].kelvin && abs(PRESETS[i].kelvin - l->kelvin) < bd) bd = abs(PRESETS[i].kelvin - l->kelvin), best = i;
    s_col_idx = best;
  }
  render_color();
  open_screen(UI_COLOR, 70, 0, true);
}

static void color_swipe(bool next) {
  HbEntity *l = color_light();
  if (!l) return;
  s_col_idx = preset_step(*l, s_col_idx, next ? 1 : -1);
  render_color();
}

// Up / down: the next light that can change colour.
static void color_target(int step) {
  int idx[HB_MAX_ENTITIES], n = 0, cur = 0;
  for (int i = 0; i < s_view.entity_count; i++) {
    const HbEntity &e = s_view.entities[i];
    if (e.kind != EntityKind::Light || !e.caps) continue;
    if (!strcmp(e.id, s_col_light)) cur = n;
    idx[n++] = i;
  }
  if (n < 2) return;
  strlcpy(s_col_light, s_view.entities[idx[((cur + step) % n + n) % n]].id, sizeof s_col_light);
  render_color();
}

static void col_apply_cb(lv_event_t *) {
  HbEntity *l = color_light();
  if (!l || hb_metered_only(*l)) return;
  const ColorPreset &p = PRESETS[s_col_idx];
  Pending *pd = pend_find(l->id, true);
  if (pd) pd->inflight++, pd->on = true, pd->brightness = l->brightness > 0 ? l->brightness : l->bmax;
  l->on = true;
  if (p.kelvin) l->kelvin = p.kelvin;
  hb_set_color(l->id, p.kelvin, p.rgb);
  char b[48];
  snprintf(b, sizeof b, "%s \xC2\xB7 %s", l->name, p.name);
  show_toast(b, true, ICON_LIGHTBULB);
}

static void build_color(lv_obj_t *t) {
  col_hint = mk_label(t, "", F_S, C_MUTED);
  lv_obj_set_style_text_letter_space(col_hint, 1, 0);
  lv_obj_align(col_hint, LV_ALIGN_CENTER, 0, -174);
  col_title = mk_label(t, "", F_M, C_TEXT);
  lv_obj_align(col_title, LV_ALIGN_CENTER, 0, -150);
  for (lv_obj_t **o : {&col_prev, &col_next}) {
    *o = mk_blank(t);
    lv_obj_set_size(*o, 64, 64);
    lv_obj_clear_flag(*o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(*o, col_sphere_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  }
  lv_obj_align(col_prev, LV_ALIGN_CENTER, -178, -6);
  lv_obj_align(col_next, LV_ALIGN_CENTER, 178, -6);
  col_sphere = mk_blank(t);  // 230 px drawn, 186 px sphere: the whole middle is the tap target
  lv_obj_set_size(col_sphere, 230, 230);
  lv_obj_align(col_sphere, LV_ALIGN_CENTER, 0, -6);
  lv_obj_set_style_radius(col_sphere, LV_RADIUS_CIRCLE, 0);
  lv_obj_add_flag(col_sphere, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(col_sphere, col_sphere_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_add_event_cb(col_sphere, col_apply_cb, LV_EVENT_CLICKED, nullptr);
  col_name = mk_label(t, "", F_L, C_TEXT);
  lv_obj_align(col_name, LV_ALIGN_CENTER, 0, 142);
  lv_obj_t *back = mk_label(t, ICON_LEFT, I_S, C_DIM);  // where the "back" swipe starts
  lv_obj_align(back, LV_ALIGN_LEFT_MID, 14, 0);
}

static void lt_color_cb(lv_event_t *) { color_open(current_light()); }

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

// As wide as the name, up to 150 px. A label that sizes itself never shows its dots.
static void md_set_src(const char *name) {
  lv_point_t sz;
  lv_txt_get_size(&sz, name, F_S, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  lv_obj_set_width(md_src, LV_MIN(sz.x, 150));
  lv_label_set_text(md_src, name);
}

static void render_music() {
  HbMedia *m = media_sel();
  if (!m) {
    md_set_src("No players");
    lv_label_set_text(md_title, "Nothing to play");
    lv_label_set_text(md_artist, "");
    dial_set(md_dial, 0, false);
    return;
  }
  const bool playing = !strcmp(m->state, "playing");
  md_set_src(m->name);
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

static void md_skip(bool next) {
  HbMedia *m = media_sel();
  if (!m) return;
  hb_media(m->id, next ? "next" : "previous");
  show_toast(next ? "Next track" : "Previous track", true, next ? ICON_NEXT : ICON_PREV);
}
static void md_skip_cb(lv_event_t *e) { md_skip((intptr_t)lv_event_get_user_data(e) > 0); }

// Volume in steps (swipe up / down in the Music app).
static void md_vol_step(int delta) {
  HbMedia *m = media_sel();
  if (!m) return;
  const int v0 = isnan(m->volume) ? 50 : (int)(m->volume * 100 + 0.5f);
  const int v = LV_CLAMP(0, v0 + delta, 100);
  hb_media(m->id, "volume_set", v / 100.0f);
  md_pend_set(*m, nullptr, v / 100.0f);
  char b[24];
  snprintf(b, sizeof b, "Volume %d%%", v);
  show_toast(b, true, ICON_VOLUME);
}

static void md_src_cb(lv_event_t *) {
  if (s_view.media_count < 2) return;
  int cur = 0;
  for (int i = 0; i < s_view.media_count; i++)
    if (!strcmp(s_view.media[i].id, md_sel)) cur = i;
  strlcpy(md_sel, s_view.media[(cur + 1) % s_view.media_count].id, sizeof md_sel);
  render_music();
}

// The pill is 34 px tall: its touch box is taller, and shows the press on the pill.
static void md_src_press_cb(lv_event_t *e) {
  lv_obj_t *chip = lv_obj_get_child(lv_event_get_target(e), 0);
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_PRESSED) lv_obj_add_state(chip, LV_STATE_PRESSED);
  else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) lv_obj_clear_state(chip, LV_STATE_PRESSED);
}

static void md_dial_cb(int v, bool done) {
  lv_label_set_text_fmt(md_vol, "Volume %d%%", v);
  if (!done) return;
  HbMedia *m = media_sel();
  if (!m) return;
  hb_media(m->id, "volume_set", v / 100.0f);
  md_pend_set(*m, nullptr, v / 100.0f);
}

// Album-art theme (hub "theme" message): the ring, play button, source icon, caption and the
// EQ take the cover's accent; null puts the default cyan back.
static lv_obj_t *md_play, *md_cap, *md_src_icon;
static void apply_music_theme(lv_color_t a, uint32_t a_hex, uint32_t a2_hex) {
  md_dial.accent = a;
  lv_obj_invalidate(md_dial.obj);
  lv_obj_set_style_bg_color(md_play, a, 0);
  lv_obj_set_style_text_color(md_src_icon, a, 0);
  lv_obj_set_style_text_color(md_cap, a, 0);
  watch_eq_set_colors(a_hex, a2_hex);
}
void ui_on_theme(uint32_t accent, uint32_t accent2, bool set) {
  if (!md_play) return;
  if (set) apply_music_theme(lv_color_hex(accent), accent, accent2);
  else apply_music_theme(C_CYAN, 0, 0);  // 0, 0 = the EQ's own palette
}

static void build_music(lv_obj_t *t) {
  dial_build(md_dial, t, C_CYAN, md_dial_cb);
  // Touch box 90 px (7 mm) tall, no wider than the pill and reaching down rather than up, so the
  // volume ring above keeps its touches (an ext_click_area would grow over it on all sides).
  lv_obj_t *hit = mk_blank(t);
  lv_obj_set_size(hit, LV_SIZE_CONTENT, 90);
  lv_obj_set_style_min_width(hit, 90, 0);
  lv_obj_align(hit, LV_ALIGN_CENTER, 0, -100);
  lv_obj_set_flex_flow(hit, LV_FLEX_FLOW_ROW);  // flex, so the box follows the pill as its text changes
  lv_obj_set_flex_align(hit, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_top(hit, 16, 0);
  lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(hit, md_src_cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(hit, md_src_press_cb, LV_EVENT_ALL, nullptr);
  lv_obj_t *src = mk_chip(hit, ICON_SPEAKER, C_CYAN, "", &md_src, nullptr, nullptr);
  lv_obj_set_style_bg_color(src, C_CARD_HI, LV_STATE_PRESSED);
  md_src_icon = lv_obj_get_child(src, 0);
  lv_label_set_long_mode(md_src, LV_LABEL_LONG_DOT);
  lv_obj_set_height(md_src, lv_font_get_line_height(F_S));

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
  lv_obj_set_ext_click_area(prev, 18);  // 56 px drawn (4.4 mm) -> 92 px to the finger (7.2 mm)
  lv_obj_t *play = mk_round_btn(t, 84, C_CYAN, ICON_PLAY, I_L, C_INK, 0, 38, md_play_cb);
  md_play = play;
  lv_obj_set_ext_click_area(play, 4);  // 84 px -> 92 px (7.2 mm); edge to edge with prev / next, no overlap
  md_play_icon = lv_obj_get_child(play, 0);
  lv_obj_t *next = mk_round_btn(t, 56, C_CARD_HI, ICON_NEXT, I_M, C_TEXT, 92, 38, nullptr);
  lv_obj_add_event_cb(next, md_skip_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);
  lv_obj_set_ext_click_area(next, 18);

  md_vol = mk_label(t, "Volume --", F_S, C_MUTED);
  lv_obj_align(md_vol, LV_ALIGN_CENTER, 0, 118);
  lv_obj_t *cap = mk_label(t, "MUSIC", F_S, C_CYAN);
  md_cap = cap;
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
static AgentsState s_agents = [] {
  AgentsState a{};
  a.five_pct = a.week_pct = a.today.runs = a.today.commits = -1;  // nothing known yet
  return a;
}();
static uint8_t s_bright_level = 0;  // forces first apply on boot
static lv_obj_t *cr_canvas, *cr_row[3], *cr_cat[3];
static uint8_t cr_step_tick = 0;
enum CrewView : uint8_t { CREW_LIST, CREW_DETAIL, CREW_TODAY };
static CrewView cr_view;
static lv_obj_t *cd_cat;

static int waiting_agent();

static uint8_t target_brightness(uint32_t idle) {
#if HB_ALWAYS_ON
  // Night sleep: the panel itself sleeps (board_set_brightness(0) sends SLPIN).
  if (HB_NIGHT_SLEEP_MS && night_now() && idle > HB_NIGHT_SLEEP_MS && !movie_active() && waiting_agent() < 0) return 0;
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
    lv_obj_invalidate(lv_scr_act());  // repaint everything: the panel may have slept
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
  if (s_screen == UI_MUSIC) {
    HbMedia *mm = media_sel();
    watch_eq_tick(mm && !strcmp(mm->state, "playing"));
    return;
  }
  if (s_screen == UI_CREW && cr_canvas) {
    cr_step_tick++;
    if (cr_view == CREW_DETAIL) lv_obj_invalidate(cd_cat);
    if (cr_view != CREW_LIST) return;
    for (int i = 0; i < 3; i++) if (cr_cat[i] && !lv_obj_has_flag(cr_row[i], LV_OBJ_FLAG_HIDDEN)) lv_obj_invalidate(cr_cat[i]);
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

static lv_obj_t *need_chip, *need_label;

static int waiting_agent() {
  for (int i = 0; i < s_agents.count && i < 4; i++)
    if (s_agents.sessions[i].state == AGENT_WAITING) return i;
  return -1;
}

// Bring the waiting agent's terminal forward (Mac side). Returns false if none is waiting.
static bool focus_waiting_agent() {
  const int i = waiting_agent();
  if (i < 0) return false;
  companion_focus_session(s_agents.sessions[i].id);
  char b[48];
  snprintf(b, sizeof b, "Opening %s", s_agents.sessions[i].repo);
  show_toast(b, true, ICON_COMPUTER);
  return true;
}

static void need_chip_cb(lv_event_t *) {
  s_last_touch = lv_tick_get();
  focus_waiting_agent();
}

// Stepped pulse at 4 Hz: a smooth lv_anim repaints the pill every frame (~300 kpx/s on an idle home).
static lv_timer_t *need_timer;
static void need_pulse_cb(lv_timer_t *) {
  static const lv_opa_t STEP[] = {255, 215, 165, 130, 165, 215};
  static uint8_t k;
  if (need_chip) lv_obj_set_style_bg_opa(need_chip, STEP[k++ % 6], 0);
}

static void refresh_need_chip() {
  if (!need_chip) return;
  const int i = waiting_agent();
  const bool show = i >= 0;
  const bool shown = !lv_obj_has_flag(need_chip, LV_OBJ_FLAG_HIDDEN);
  if (show) {
    char b[48];
    snprintf(b, sizeof b, "Needs you: %s", s_agents.sessions[i].repo);
    lv_label_set_text(need_label, b);
  }
  if (show == shown) return;
  // The pill takes the avatar caption's place (same spot): hide the caption while it shows.
  if (hero_sub) lv_obj_set_style_opa(hero_sub, show ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
  if (show) {
    lv_obj_clear_flag(need_chip, LV_OBJ_FLAG_HIDDEN);
    if (!need_timer) need_timer = lv_timer_create(need_pulse_cb, 250, nullptr);
  } else {
    if (need_timer) lv_timer_del(need_timer), need_timer = nullptr;
    lv_obj_set_style_bg_opa(need_chip, LV_OPA_COVER, 0);
    lv_obj_add_flag(need_chip, LV_OBJ_FLAG_HIDDEN);
  }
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

  // "Needs you": an agent is waiting for input. Pulses while any session waits (the pop-in only lasts
  // 45 s); a tap brings that session's terminal forward on the Mac. Focus only: never approves anything.
  need_chip = mk_blank(t);
  lv_obj_set_size(need_chip, 224, 70);  // 19 x 7.1 mm (audit scale): clears the 7 mm minimum
  lv_obj_align(need_chip, LV_ALIGN_CENTER, 0, 110);  // the avatar caption's spot, above the small cat
  lv_obj_set_style_radius(need_chip, 35, 0);
  lv_obj_set_style_bg_color(need_chip, lv_color_hex(0xf59e0b), 0);
  lv_obj_set_style_bg_opa(need_chip, LV_OPA_COVER, 0);
  lv_obj_add_flag(need_chip, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_ext_click_area(need_chip, 10);
  lv_obj_add_event_cb(need_chip, need_chip_cb, LV_EVENT_CLICKED, nullptr);
  need_label = mk_label(need_chip, "", F_S, lv_color_hex(0x1a1208));
  lv_label_set_long_mode(need_label, LV_LABEL_LONG_DOT);
  lv_obj_set_width(need_label, 200);
  lv_obj_set_style_text_align(need_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_center(need_label);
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
// Crew (SWIPE UP), Agents 2.0: a list, one session's result, and today's recap
// ======================================================================
// List:   who needs you / works / finished. Tap a waiting row = bring its window forward (focus only);
//         tap any other row = its detail. Tap the header = today.
// Detail: what it did, how long it took, and one button that opens it on the Mac.
// Today:  the day's totals and a 24 h ring. Rim on the list: real plan limits, else the same ring.

static char cr_sel[40];  // session id shown in the detail
static lv_obj_t *cr_head, *cr_foot;
static lv_obj_t *cr_repo[3], *cr_step[3], *cr_tag[3];
static lv_obj_t *cr_list, *cr_detail, *cr_today;
static lv_obj_t *cd_repo, *cd_when, *cd_text, *cd_meta;
static lv_obj_t *ct_time, *ct_num[3];

static bool is_gemini_session(const AgentInfo &a) {
  if (a.provider[0]) return strcasecmp(a.provider, "gemini") == 0;
  return strcasestr(a.id, "gem") || strcasestr(a.repo, "gem") || strcasestr(a.task, "gem");
}

static uint32_t agent_col(const AgentInfo &a) {
  return a.state == AGENT_WAITING ? 0xf59e0b
       : a.state == AGENT_ERROR   ? 0xef4444
       : is_gemini_session(a)     ? 0x60a5fa
                                  : 0x34d399;
}

static int crew_find(const char *id) {
  for (int i = 0; i < s_agents.count && i < 4; i++)
    if (!strcmp(s_agents.sessions[i].id, id)) return i;
  return -1;
}

// "45s", "4m", "1h 05m"
static void fmt_dur(char *b, size_t n, int s) {
  if (s < 60) snprintf(b, n, "%ds", LV_MAX(s, 0));
  else if (s < 3600) snprintf(b, n, "%dm", s / 60);
  else snprintf(b, n, "%dh %02dm", s / 3600, s / 60 % 60);
}

// 24 h around the rim, midnight at the top: the busier the hour, the brighter.
static void hours_ring_draw(lv_draw_ctx_t *ctx, lv_point_t c) {
  static const uint32_t LV[] = {0x22242c, 0x1f5f4a, 0x258a68, 0x2db386, 0x34d399};
  const char *h = s_agents.today.hours;
  const bool have = strlen(h) == 24;
  for (int i = 0; i < 24; i++) {
    const int v = have ? LV_CLAMP(0, h[i] - '0', 4) : 0;
    pixel_arc_draw(ctx, c, 212, 10, 270 + i * 15 + 1, 270 + i * 15 + 14, lv_color_hex(LV[v]), LV_OPA_COVER);
  }
}

static bool limits_known() { return s_agents.five_pct >= 0 || s_agents.week_pct >= 0; }

static void limit_arc_draw(lv_draw_ctx_t *ctx, lv_point_t c, int a0, int pct, uint32_t col) {
  pixel_arc_draw(ctx, c, 212, 10, a0, a0 + 140, lv_color_hex(0x22242c), LV_OPA_COVER);
  if (pct >= 90) col = 0xef4444;
  if (pct > 0) pixel_arc_draw(ctx, c, 212, 10, a0, a0 + 140 * LV_MIN(pct, 100) / 100, lv_color_hex(col), LV_OPA_COVER);
}

static void cr_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  const lv_point_t c = {(lv_coord_t)(o->coords.x1 + CX), (lv_coord_t)(o->coords.y1 + CY)};
  if (cr_view == CREW_TODAY) return hours_ring_draw(ctx, c);
  if (cr_view == CREW_DETAIL) {
    const int i = crew_find(cr_sel);
    pixel_arc_draw(ctx, c, 212, 10, 0, 360, lv_color_hex(i >= 0 ? agent_col(s_agents.sessions[i]) : 0x22242c), LV_OPA_50);
    return;
  }
  if (limits_known()) {
    limit_arc_draw(ctx, c, 110, s_agents.five_pct, 0xf59e0b);   // left: 5-hour
    limit_arc_draw(ctx, c, -70, s_agents.week_pct, 0xc3a6ff);   // right: weekly
  } else {
    hours_ring_draw(ctx, c);
  }
  // Dashed pixel row dividers
  pixel_hline_draw(ctx, c.x - 146, c.x + 146, c.y - 38, 6, 3, 14, lv_color_hex(0x2c2c38), LV_OPA_COVER);
  pixel_hline_draw(ctx, c.x - 146, c.x + 146, c.y + 52, 6, 3, 14, lv_color_hex(0x2c2c38), LV_OPA_COVER);
}

// user data: row 0..2, or -1 for the session in the detail
static void cr_cat_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_obj_t *o = lv_event_get_target(e);
  const int row = (int)(intptr_t)lv_event_get_user_data(e);
  const int idx = row < 0 ? crew_find(cr_sel) : row, px = row < 0 ? 6 : 4;
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  if (idx < 0 || idx >= s_agents.count) {
    chonk_draw_centered(ctx, CHONK_IDLE_0, (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2, px,
                        lv_color_hex(0x3a3a44), lv_color_hex(0x555562), false);
    return;
  }
  const AgentInfo &ag = s_agents.sessions[idx];
  const bool odd = cr_step_tick & 1;
  ChonkFrameId fid = ag.state == AGENT_WAITING ? (odd ? CHONK_WAITING_0 : CHONK_WAITING_1)
                   : ag.state == AGENT_DONE    ? CHONK_DONE
                   : ag.state == AGENT_ERROR   ? CHONK_ERROR
                                               : (odd ? CHONK_WORKING_0 : CHONK_WORKING_1);
  chonk_draw_centered(ctx, fid, (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2, px,
                      lv_color_hex(agent_col(ag)), lv_color_hex(0xffd166), false);
}

static void render_crew();

static void crew_show(CrewView v) {
  cr_view = v;
  render_crew();
}

// One level up inside Crew. False when it already shows the list.
static bool crew_back() {
  if (cr_view == CREW_LIST) return false;
  crew_show(CREW_LIST);
  return true;
}

static void crew_open_session(const char *id) {
  strlcpy(cr_sel, id, sizeof cr_sel);
  crew_show(crew_find(cr_sel) >= 0 ? CREW_DETAIL : CREW_LIST);
}

static void crew_focus(const AgentInfo &a) {
  companion_focus_session(a.id);
  char b[48];
  snprintf(b, sizeof b, "Opening %s", a.repo);
  show_toast(b, true, ICON_COMPUTER);
}

static void cr_row_tap_cb(lv_event_t *e) {
  const int idx = (int)(intptr_t)lv_event_get_user_data(e);
  if (idx >= s_agents.count || !s_agents.sessions[idx].id[0]) return;
  const AgentInfo &a = s_agents.sessions[idx];
  if (a.state == AGENT_WAITING) crew_focus(a);  // it needs you: one tap, straight there
  else crew_open_session(a.id);
}

static void cr_head_tap_cb(lv_event_t *) {
  if (s_agents.today.runs >= 0) crew_show(CREW_TODAY);
}

static void cd_open_cb(lv_event_t *) {
  const int i = crew_find(cr_sel);
  if (i >= 0) crew_focus(s_agents.sessions[i]);
}

static void crew_back_cb(lv_event_t *) { crew_back(); }

static void render_crew_detail(const AgentInfo &a) {
  char b[96], d[16], g[16];
  lv_label_set_text(cd_repo, a.repo[0] ? a.repo : "session");
  fmt_dur(d, sizeof d, a.run_s);
  fmt_dur(g, sizeof g, a.ago_s);
  if (a.state == AGENT_DONE) {
    if (a.run_s >= 0 && a.ago_s >= 60) snprintf(b, sizeof b, "Took %s \xC2\xB7 %s ago", d, g);
    else if (a.run_s >= 0) snprintf(b, sizeof b, "Took %s \xC2\xB7 just now", d);
    else snprintf(b, sizeof b, "Finished");
  } else {
    const char *st = a.state == AGENT_WAITING ? "Needs input" : a.state == AGENT_ERROR ? "Error" : "Working";
    if (a.run_s >= 0) snprintf(b, sizeof b, "%s \xC2\xB7 %s", st, d);
    else snprintf(b, sizeof b, "%s", st);
  }
  lv_label_set_text(cd_when, b);
  lv_obj_set_style_text_color(cd_when, lv_color_hex(agent_col(a)), 0);
  lv_label_set_text(cd_text, a.state != AGENT_DONE ? (a.step[0] ? a.step : "Working")
                           : a.result[0]           ? a.result
                                                   : "Finished. No summary for this one.");
  b[0] = 0;
  if (a.edits > 0) snprintf(b, sizeof b, "%d file%s edited", a.edits, a.edits == 1 ? "" : "s");
  if (a.bg > 0) snprintf(b + strlen(b), sizeof b - strlen(b), "%s%d task%s still running",
                           b[0] ? " \xC2\xB7 " : "", a.bg, a.bg == 1 ? "" : "s");
  lv_label_set_text(cd_meta, b);
  lv_obj_invalidate(cd_cat);
}

static void render_crew_today() {
  const AgentsToday &t = s_agents.today;
  char b[24];
  if (t.mins > 0) fmt_dur(b, sizeof b, t.mins * 60);
  else strlcpy(b, t.runs > 0 ? "<1m" : "0m", sizeof b);
  lv_label_set_text(ct_time, b);
  const int v[3] = {t.runs, t.commits, t.edits};
  for (int i = 0; i < 3; i++) {
    if (v[i] >= 0) snprintf(b, sizeof b, "%d", v[i]);
    else strlcpy(b, "-", sizeof b);
    lv_label_set_text(ct_num[i], b);
  }
}

static void set_shown(lv_obj_t *o, bool on) {
  if (on) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void render_crew() {
  if (!cr_canvas) return;
  const int sel = cr_view == CREW_DETAIL ? crew_find(cr_sel) : -1;
  if (cr_view == CREW_DETAIL && sel < 0) cr_view = CREW_LIST;  // that session is gone
  set_shown(cr_list, cr_view == CREW_LIST);
  set_shown(cr_detail, cr_view == CREW_DETAIL);
  set_shown(cr_today, cr_view == CREW_TODAY);
  lv_obj_invalidate(cr_canvas);
  if (cr_view == CREW_DETAIL) return render_crew_detail(s_agents.sessions[sel]);
  if (cr_view == CREW_TODAY) return render_crew_today();

  char buf[64], d[16];
  const AgentsToday &t = s_agents.today;
  if (t.runs > 0) {
    if (t.mins > 0) fmt_dur(d, sizeof d, t.mins * 60);
    else strlcpy(d, "<1m", sizeof d);
    snprintf(buf, sizeof buf, "Today \xC2\xB7 %d run%s \xC2\xB7 %s", t.runs, t.runs == 1 ? "" : "s", d);
  } else {
    strlcpy(buf, t.runs == 0 ? "No runs yet today" : "Agents", sizeof buf);
  }
  lv_label_set_text(cr_head, buf);

  buf[0] = 0;
  if (s_agents.five_pct >= 0) snprintf(buf, sizeof buf, "#f59e0b 5h %d%%#", s_agents.five_pct);
  if (s_agents.week_pct >= 0)
    snprintf(buf + strlen(buf), sizeof buf - strlen(buf), "%s#c3a6ff week %d%%#", buf[0] ? "    " : "", s_agents.week_pct);
  lv_label_set_text(cr_foot, buf);

  for (int i = 0; i < 3; i++) {
    if (i < s_agents.count) {
      const AgentInfo &a = s_agents.sessions[i];
      const bool gem = is_gemini_session(a);
      lv_label_set_text(cr_repo[i], a.repo[0] ? a.repo : "session");
      const char *st = a.state == AGENT_WAITING ? "Needs input"
                     : a.state == AGENT_DONE    ? (a.result[0] ? a.result : "Done")
                     : a.state == AGENT_ERROR   ? "Error"
                                                : (a.step[0] ? a.step : "Working");
      lv_label_set_text(cr_step[i], st);
      // right: how long ago it finished / how long it has been running, else which agent it is
      const int s = a.state == AGENT_DONE ? a.ago_s : a.run_s;
      if (a.state == AGENT_DONE && s >= 0 && s < 60) strlcpy(d, "now", sizeof d);
      else if (s >= 0) fmt_dur(d, sizeof d, s);
      else strlcpy(d, gem ? "GEM" : "CLD", sizeof d);
      lv_label_set_text(cr_tag[i], d);
      lv_obj_set_style_text_color(cr_tag[i], a.state == AGENT_DONE ? C_MUTED : lv_color_hex(agent_col(a)), 0);
      set_shown(cr_row[i], true);
      lv_obj_invalidate(cr_cat[i]);
    } else if (i == 0 && s_agents.count == 0) {
      lv_label_set_text(cr_repo[i], "No active agents");
      lv_label_set_text(cr_step[i], "Claude & Gemini idle");
      lv_label_set_text(cr_tag[i], "");
      set_shown(cr_row[i], true);
      lv_obj_invalidate(cr_cat[i]);
    } else {
      set_shown(cr_row[i], false);
    }
  }
}

static lv_obj_t *mk_page(lv_obj_t *t) {
  lv_obj_t *o = mk_blank(t);
  lv_obj_set_size(o, SCR, SCR);
  return o;
}

static lv_obj_t *mk_centered(lv_obj_t *p, const lv_font_t *f, lv_color_t col, int y, int w, const char *txt = "") {
  lv_obj_t *l = mk_label(p, txt, f, col);
  lv_obj_set_width(l, w);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  lv_obj_set_height(l, lv_font_get_line_height(f));
  lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
  return l;
}

static void build_crew(lv_obj_t *t) {
  cr_canvas = mk_page(t);
  lv_obj_add_event_cb(cr_canvas, cr_draw_cb, LV_EVENT_DRAW_MAIN, nullptr);

  // ---- list ----
  cr_list = mk_page(t);
  lv_obj_clear_flag(cr_list, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t *hit = mk_blank(cr_list);
  lv_obj_set_size(hit, 250, 90);  // 7 mm, down to the first row
  lv_obj_align(hit, LV_ALIGN_CENTER, 0, -172);
  lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(hit, cr_head_tap_cb, LV_EVENT_CLICKED, nullptr);
  cr_head = mk_centered(cr_list, F_S, C_TEXT, -148, 236);
  cr_foot = mk_centered(cr_list, F_S, C_MUTED, 160, 220);
  lv_label_set_recolor(cr_foot, true);

  static const int16_t RY[3] = {-82, 8, 98};  // edge to edge
  for (int i = 0; i < 3; i++) {
    cr_row[i] = mk_blank(cr_list);
    lv_obj_set_size(cr_row[i], 322, 90);  // 7 mm tall
    lv_obj_align(cr_row[i], LV_ALIGN_CENTER, 0, RY[i]);
    lv_obj_add_flag(cr_row[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(cr_row[i], cr_row_tap_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

    cr_cat[i] = mk_blank(cr_row[i]);
    lv_obj_set_size(cr_cat[i], 54, 46);
    lv_obj_align(cr_cat[i], LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_clear_flag(cr_cat[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(cr_cat[i], cr_cat_draw_cb, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)i);

    cr_repo[i] = mk_label(cr_row[i], "", F_M, C_TEXT);
    lv_obj_set_width(cr_repo[i], 192);
    lv_label_set_long_mode(cr_repo[i], LV_LABEL_LONG_DOT);
    lv_obj_set_height(cr_repo[i], lv_font_get_line_height(F_M));
    lv_obj_align(cr_repo[i], LV_ALIGN_LEFT_MID, 62, -13);

    cr_step[i] = mk_label(cr_row[i], "", F_S, C_MUTED);
    lv_obj_set_width(cr_step[i], 246);
    lv_label_set_long_mode(cr_step[i], LV_LABEL_LONG_DOT);
    lv_obj_set_height(cr_step[i], lv_font_get_line_height(F_S));  // one line: a result is longer
    lv_obj_align(cr_step[i], LV_ALIGN_LEFT_MID, 62, 14);

    cr_tag[i] = mk_label(cr_row[i], "", F_S, C_MUTED);
    lv_obj_align(cr_tag[i], LV_ALIGN_RIGHT_MID, -8, -13);
  }

  // ---- one session ----  (a tap anywhere but the button goes back)
  cr_detail = mk_page(t);
  lv_obj_add_flag(cr_detail, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(cr_detail, crew_back_cb, LV_EVENT_CLICKED, nullptr);
  cd_cat = mk_blank(cr_detail);
  lv_obj_set_size(cd_cat, 80, 66);
  lv_obj_align(cd_cat, LV_ALIGN_CENTER, 0, -150);
  lv_obj_clear_flag(cd_cat, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(cd_cat, cr_cat_draw_cb, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)-1);
  cd_repo = mk_centered(cr_detail, F_L, C_TEXT, -98, 340);
  cd_when = mk_centered(cr_detail, F_S, C_MUTED, -70, 320);
  cd_text = mk_centered(cr_detail, F_M, C_TEXT, 2, 350);
  lv_obj_set_height(cd_text, 4 * lv_font_get_line_height(F_M) + 3 * lv_obj_get_style_text_line_space(cd_text, 0));
  lv_obj_align(cd_text, LV_ALIGN_CENTER, 0, 2);
  cd_meta = mk_centered(cr_detail, F_S, C_MUTED, 72, 320);
  lv_obj_t *press = mk_blank(cr_detail);  // 7 mm tall to touch, 5 mm to look at
  lv_obj_set_size(press, 208, 91);
  lv_obj_align(press, LV_ALIGN_CENTER, 0, 132);
  lv_obj_add_flag(press, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(press, cd_open_cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_t *btn = mk_blank(press);
  lv_obj_set_size(btn, 208, 66);
  lv_obj_center(btn);
  lv_obj_clear_flag(btn, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_bg_color(btn, C_CARD_HI, 0);
  lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(btn, 6, 0);
  lv_obj_center(mk_label(btn, "Open on Mac", F_M, C_TEXT));

  // ---- today ----
  cr_today = mk_page(t);
  lv_obj_add_flag(cr_today, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(cr_today, crew_back_cb, LV_EVENT_CLICKED, nullptr);
  static const char *const HR[4] = {"0", "6", "12", "18"};
  static const int16_t HX[4] = {0, 184, 0, -184}, HY[4] = {-184, 0, 184, 0};
  for (int i = 0; i < 4; i++) lv_obj_align(mk_label(cr_today, HR[i], F_S, C_MUTED), LV_ALIGN_CENTER, HX[i], HY[i]);
  mk_centered(cr_today, F_M, lv_color_hex(0x34d399), -112, 200, "Today");
  ct_time = mk_centered(cr_today, F_XL, C_TEXT, -58, 280);
  mk_centered(cr_today, F_S, C_MUTED, -26, 280, "agents at work");
  static const char *const CAP[3] = {"runs", "commits", "files"};
  for (int i = 0; i < 3; i++) {
    ct_num[i] = mk_centered(cr_today, F_XL, C_TEXT, 46, 100);
    lv_obj_align(ct_num[i], LV_ALIGN_CENTER, (i - 1) * 104, 46);
    lv_obj_align(mk_centered(cr_today, F_S, C_MUTED, 78, 100, CAP[i]), LV_ALIGN_CENTER, (i - 1) * 104, 78);
  }
}

static void render_screen(int s) {
  switch (s) {
    case UI_MUSIC: render_music(); break;
    case UI_MAC: render_mac(); break;
    case UI_CREW: render_crew(); break;
    case UI_CONTROLS: render_controls(); break;
    case UI_TILES:
      watch_tiles_set_room(s_view.temperature, s_view.humidity, s_view.pm25, nullptr);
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
  if (s == UI_CLOCK) return;  // retired slot: an empty container
  if (s != UI_MAC) hb_refresh();
  const int prev = s_screen;
  s_screen = s;
  if (s == UI_CREW) cr_view = CREW_LIST;  // always opens on the list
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

// HomeBot scenes / skills as reported (the board no longer runs scenes itself: the user asked
// for direct device control instead; kept for action results and the hub's toasts).
static HbAction s_actions[HB_MAX_ACTIONS];
static int s_action_count;
static char s_scene_running[48];  // action id whose result gets a toast

// ======================================================================
// Gestures: one hook on the touch driver sees every sample first
// ======================================================================

static lv_indev_t *s_indev;
static void (*s_orig_read)(lv_indev_drv_t *, lv_indev_data_t *);

static struct {
  bool down;
  lv_point_t p0, p;
  uint32_t t0;
  int screen0;   // screen when the finger went down; APP_MOVIE = the Cinema app
  bool moved, swipe, dial;
} T;

// ---------- apps vs cards ----------
// Cards (Crew, Tiles, Home controls) are glances: a swipe across them goes home.
// Apps (Cinema, Music, Lights colour) are immersive, like on a watch: every swipe belongs to the
// app. Two ways out of an app, both universal: the BOOT button, or a swipe in from the left rim.
#define APP_MOVIE 100
#define EDGE_R 176      // a touch this far from the centre (within ~57 px / 4.4 mm of the rim) starts at the edge
static bool is_app(int s) { return s == APP_MOVIE || s == UI_MUSIC || s == UI_COLOR; }
static bool edge_back(lv_point_t p0, int dx, int dy) {
  const float r0 = dist(p0.x - CX, p0.y - CY);
  return r0 >= EDGE_R && p0.x < CX - 110 && dx >= SWIPE_EXIT_PX && dx > 2 * abs(dy);
}
static void color_open(HbEntity *l);
static void color_swipe(bool next);
static void color_target(int step);
static void app_back();


static void open_from_home(int s) {
  switch (s) {
    case UI_MUSIC: open_screen(s, 70, 0, true); break;
    case UI_MAC: open_screen(s, 0, 70, true); break;
    case UI_CREW: open_screen(s, 0, 70, true); break;
    case UI_CONTROLS: open_screen(s, 0, -70, true); break;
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
    T.screen0 = movie_active() ? APP_MOVIE : s_screen;
    if (T.screen0 == APP_MOVIE) movie_touch_down();
    T.dial = (T.screen0 == UI_MUSIC && dial_grab(md_dial, p.x - CX, p.y - CY)) ||
             (T.screen0 == UI_CONTROLS && ctl_on_light() && dial_grab(lt_dial, p.x - CX, p.y - CY));
    s_last_touch = now;
    return;
  }
  if (down) {  // moving or holding
    T.p = p;
    s_last_touch = now;
    const float d = dist(p.x - T.p0.x, p.y - T.p0.y);
    if (d > TAP_SLOP_PX) T.moved = true;
    if (!T.swipe && !T.dial && d > SWIPE_PX) {
      T.swipe = true;
      hold_confirm_cancel();  // a swipe is never a confirm-hold (LVGL stops sending PRESSING now)
      // In the Cinema app the seek ring is an LVGL arc that takes its own drags: a touch that
      // starts on it is left alone (movie.cpp ignores drags that don't start at the knob).
      const bool on_movie_ring = T.screen0 == APP_MOVIE && dist(T.p0.x - CX, T.p0.y - CY) > 180;
      if (s_indev && !on_movie_ring) lv_indev_wait_release(s_indev);  // pressed object gets PRESS_LOST
    }
    return;
  }
  if (!T.down) return;
  T.down = false;  // finger up
  if (board_touch_take_cancel()) {  // the panel stopped answering mid-touch: do nothing
    hold_confirm_cancel();
    if (s_indev) lv_indev_wait_release(s_indev);
    return;
  }
  const int dx = T.p.x - T.p0.x, dy = T.p.y - T.p0.y;
  if (T.screen0 == APP_MOVIE) {
    if (!T.swipe || !movie_active() || movie_ring_took_touch()) return;
    if (edge_back(T.p0, dx, dy)) return movie_dismiss();
    if (dist(dx, dy) < SWIPE_EXIT_PX) return;
    if (abs(dx) >= abs(dy)) movie_swipe(dx < 0 ? MOVIE_LEFT : MOVIE_RIGHT);
    else movie_swipe(dy < 0 ? MOVIE_UP : MOVIE_DOWN);
    return;
  }
  if (T.swipe && T.screen0 != UI_MAC && T.screen0 != UI_HOME) {
    // Leaving a card takes a deliberate swipe: a short wobble does nothing (the press is still
    // cancelled, so no button fires either).
    if (dist(dx, dy) < SWIPE_EXIT_PX) return;
    // On Music, a drag that starts on the volume ring and runs along it is a missed knob grab,
    // not "take me home": only a swipe across the screen (mostly radial) leaves.
    const float sx = T.p0.x - CX, sy = T.p0.y - CY, r0 = dist(sx, sy);
    const bool on_dial = T.screen0 == UI_MUSIC || (T.screen0 == UI_CONTROLS && ctl_on_light());
    if (on_dial && r0 > DIAL_TOUCH_R - 30) {
      const float radial = fabsf((dx * sx + dy * sy) / r0), tangential = fabsf((dx * sy - dy * sx) / r0);
      if (tangential > radial) return;
    }
  }
  if (T.swipe && is_app(T.screen0)) {
    if (edge_back(T.p0, dx, dy)) return app_back();
    if (T.screen0 == UI_MUSIC) {
      // finger left = next track (the list moves on), right = previous; up / down = volume
      if (abs(dx) >= abs(dy)) md_skip(dx < 0);
      else md_vol_step(dy < 0 ? 10 : -10);
    } else if (T.screen0 == UI_COLOR) {
      if (abs(dx) >= abs(dy)) color_swipe(dx < 0);  // browse the colour spheres
      else color_target(dy > 0 ? 1 : -1);          // which light
    }
    return;
  }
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
        if (dy > 0) controls_goto(0);  // actionable card first
        open_from_home(dy < 0 ? UI_CREW : UI_CONTROLS);  // finger up -> Crew, finger down -> Home controls
      }
    } else if (T.screen0 == UI_TILES) {
      if (abs(dx) >= abs(dy)) {
        if (dx < 0) watch_tiles_next();
        else if (!watch_tiles_prev()) open_screen(UI_MAC, 0, 0, false);
      } else {
        open_screen(UI_MAC, 0, 0, false);
      }
    } else if (T.screen0 == UI_CONTROLS) {
      // the stack sits above home: finger down = the next card up the stack, finger up = back
      if (abs(dy) > abs(dx)) {
        if (dy > 0) controls_next();
        else if (!controls_prev()) open_screen(UI_MAC, 0, 0, false);
      } else {
        open_screen(UI_MAC, 0, 0, false);
      }
    } else if (T.screen0 == UI_CREW && crew_back()) {
      return;  // from a result or today's recap: back to the list first
    } else {
      open_screen(UI_MAC, 0, 0, false);  // any other card, and the legacy v1 home
    }
    return;
  }
  if (T.screen0 == UI_HOME && s_screen == UI_HOME && !T.moved) face_tap();
}

// ---------- back, the BOOT button and flicks ----------

// One level up: an app goes to where it was opened from, a card goes home.
static void app_back() {
  if (movie_active()) return movie_dismiss();
  if (s_screen == UI_COLOR) return open_screen(UI_CONTROLS, -70, 0, true);
  if (s_screen == UI_CREW && crew_back()) return;
  if (s_screen != UI_MAC) open_screen(UI_MAC, 0, 0, false);
}

// BOOT key (GPIO0): short press = back, like a watch's back key; long press = home from anywhere
// (it also leaves the Cinema app). On home, a short press goes back into a film that is still on
// (the Cinema app was left with BOOT or the edge swipe); otherwise it just wakes the screen.
#define BTN_LONG_MS 700
#define BTN_SETUP_HINT_MS 2500
#define BTN_SETUP_MS 5000
static void button_tick_cb(lv_timer_t *) {
  static uint8_t hist;          // last samples, 1 = down (20 ms apart: 3 in a row debounces)
  static bool down, long_done, setup_hint, setup_done;
  static uint32_t down_at;
  hist = (uint8_t)((hist << 1) | board_boot_button());
  const uint32_t now = lv_tick_get();
  if (!down && (hist & 7) == 7) {
    down = true, long_done = false, setup_hint = false, setup_done = false, down_at = now;
    lv_disp_trig_activity(nullptr);
    s_last_touch = now;
  } else if (down && !long_done && now - down_at >= BTN_LONG_MS) {
    long_done = true;
    if (movie_active()) movie_dismiss();
    if (s_screen != UI_MAC) open_screen(UI_MAC, 0, 0, false);
    show_toast("Home", true, ICON_HOME);
  } else if (down && long_done && !setup_hint && now - down_at >= BTN_SETUP_HINT_MS) {
    setup_hint = true;
    show_toast("Keep holding: setup", true, ICON_WIFI);
  } else if (down && long_done && !setup_done && now - down_at >= BTN_SETUP_MS) {
    setup_done = true;
    provision_request_setup();  // setup network + open settings page for 10 minutes
  } else if (down && (hist & 7) == 0) {
    down = false;
    if (!long_done && s_awake) {
      if (s_screen == UI_MAC && !movie_active()) {
        if (!movie_resume()) focus_waiting_agent();  // a film first, else the agent that needs you
      } else {
        app_back();
      }
    }
  }
}

// ---------- Cinema lights scene ----------
#define SCENE_DIM_PCT 20
struct SceneSaved {
  char id[48];
  int brightness;  // device scale, -1 unknown
};
static SceneSaved s_scene[HB_MAX_ENTITIES];
static int s_scene_n = -1;  // -1: not dimmed

int ui_dim_scene_toggle() {
  if (s_scene_n >= 0) {
    ui_dim_scene_restore();
    return UI_SCENE_RESTORED;
  }
  int n = 0;
  for (int i = 0; i < s_server.entity_count; i++) {
    const HbEntity &e = s_server.entities[i];
    if (e.kind != EntityKind::Light || !e.on || hb_metered_only_id(e.id)) continue;
    const int target = LV_MAX(1, (e.bmax * SCENE_DIM_PCT + 50) / 100);
    strlcpy(s_scene[n].id, e.id, sizeof s_scene[n].id);
    s_scene[n].brightness = e.brightness;
    n++;
    if (e.brightness < 0 || e.brightness > target) hb_set_light(e.id, target);
  }
  if (!n) return UI_SCENE_NONE;
  s_scene_n = n;
  return UI_SCENE_DIMMED;
}

void ui_dim_scene_restore() {
  if (s_scene_n < 0) return;
  for (int i = 0; i < s_scene_n; i++)
    if (s_scene[i].brightness > 0) hb_set_light(s_scene[i].id, s_scene[i].brightness);
  s_scene_n = -1;
}

// Double flicks (flick.h). App actions only: nothing here switches a light or a plug.
void ui_flick(int dir) {
  if (!s_awake) return;
  s_last_touch = lv_tick_get();
  if (movie_active()) {
    if (dir == FLICK_UP) movie_skip();
    else if (dir == FLICK_LEFT) movie_swipe(MOVIE_LEFT);
    else if (dir == FLICK_RIGHT) movie_swipe(MOVIE_RIGHT);
    return;
  }
  if (s_screen == UI_MUSIC && (dir == FLICK_LEFT || dir == FLICK_RIGHT)) return md_skip(dir == FLICK_RIGHT);
  if (s_screen == UI_COLOR && (dir == FLICK_LEFT || dir == FLICK_RIGHT)) return color_swipe(dir == FLICK_RIGHT);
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
  const float px0 = px, py0 = py;
  px = x, py = y, pz = z;
  if (!have_prev) {
    have_prev = true;
    return;
  }
  if (!screen_off) {
    face_imu(x, y, z, jolt);
    float sx, sy;
    face_screen_axes(x - px0, y - py0, &sx, &sy);
    const int f = flick_feed(sx, sy, jolt, lv_tick_get());
    if (f != FLICK_NONE) ui_flick(f);
  }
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

static bool agents_busy() {
  for (int i = 0; i < s_agents.count && i < 4; i++)
    if (s_agents.sessions[i].state == AGENT_WORKING || s_agents.sessions[i].state == AGENT_WAITING) return true;
  return false;
}

// How long the current card may stay up without a touch before going home (0 = never).
static uint32_t overlay_dwell_ms(int s) {
  switch (s) {
    case UI_MAC: return 0;
    case UI_HOME: return LEGACY_HOME_RETURN_MS;
    case UI_MUSIC: {
      HbMedia *m = media_sel();
      if (m && !strcmp(m->state, "playing")) return HB_LIVE_RETURN_MS;
      break;
    }
    case UI_CREW:
      if (agents_busy()) return HB_LIVE_RETURN_MS;
      break;
    default: break;
  }
  return HB_FACE_RETURN_MS;
}

static void power_tick_cb(lv_timer_t *) {
  imu_tick(s_bright_level == 0);
  const uint32_t idle = lv_disp_get_inactive_time(nullptr);
  const uint32_t dwell = overlay_dwell_ms(s_screen);
  if (dwell && !T.down && !movie_active() && lv_tick_elaps(s_last_touch) > dwell) open_screen(UI_MAC, 0, 0, false);
  apply_brightness(target_brightness(idle));
}

bool ui_is_awake() { return s_awake; }
int ui_current_screen() { return s_screen; }
int ui_crew_view() { return cr_view; }

static void clock_tick_cb(lv_timer_t *) {
  time_t now = time(nullptr);
  if (now < 1700000000) return;  // NTP not synced yet
  struct tm tm;
  localtime_r(&now, &tm);
  char buf[8];
  strftime(buf, sizeof buf, "%H:%M", &tm);
  if (strcmp(buf, lv_label_get_text(home_time))) lv_label_set_text(home_time, buf);
  if (s_screen == UI_MUSIC) {
    HbMedia *mm = media_sel();
    watch_eq_tick(mm && !strcmp(mm->state, "playing"));
    return;
  }
  if (s_screen == UI_CREW && cr_canvas) {
    cr_step_tick++;
    render_crew();
  }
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
  const bool was_busy = agents_busy();
  s_agents = ag;
  // The last agent just finished while you watch: give its result the normal minute, don't jump home.
  if (was_busy && !agents_busy() && s_screen == UI_CREW) s_last_touch = lv_tick_get();
  refresh_agent_dots();
  refresh_need_chip();
  if (mac_chonk) lv_obj_invalidate(mac_chonk);
  if (hero_cat) lv_obj_invalidate(hero_cat);
  if (hero_open) hero_update_text();
  if (s_screen == UI_CREW) render_crew();
}

// Tapping a pop-in opens what it is about and tells the hub it was seen.
static void popin_tapped(const PopinEvent &ev) {
  companion_seen(ev.kind);
  if (!strcmp(ev.kind, "agent_waiting") && ev.id[0]) companion_focus_session(ev.id);  // focus, never approve
  if (movie_active()) return;
  const char *t = ev.target;
  const int s = (!strcmp(t, "crew") || !strcmp(t, "recap")) ? UI_CREW
              : (!strcmp(t, "music") || !strcmp(t, "media")) ? UI_MUSIC
              : !strcmp(t, "tiles") ? UI_TILES
              : (!strcmp(t, "home") || !strcmp(t, "room")) ? UI_CONTROLS
                                  : UI_MAC;
  s_last_touch = lv_tick_get();
  open_screen(s, 0, 0, false);
  if (s_screen != UI_CREW) return;
  if (!strcmp(ev.kind, "agent_done") && ev.id[0]) crew_open_session(ev.id);  // straight to what it did
  else if (!strcmp(t, "recap") && s_agents.today.runs >= 0) crew_show(CREW_TODAY);
}

void ui_on_event(const PopinEvent &ev) {
  uint32_t col = s_ctx.accent ? s_ctx.accent : 0xe07a5f;
  chonk_popin_show(ev, col);
}

void ui_on_voice(const char *state) {
  voice_face_show(state);
  if (voice_face_visible()) lv_disp_trig_activity(nullptr);  // wake a sleeping panel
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

void ui_controls_goto(int page) { controls_goto(page); }
int ui_controls_page() { return s_ctl_page; }
int ui_controls_count() { return s_ctl_n; }

void ui_init() {
  init_styles();
  lv_obj_t *scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, C_BG, 0);
  lv_obj_set_style_text_font(scr, F_M, 0);
  lv_obj_set_style_text_color(scr, C_TEXT, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  build_home(scr);
  for (int i = 1; i < UI_SCREEN_COUNT; i++) ov[i] = mk_overlay(scr);
  build_music(ov[UI_MUSIC]);
  watch_eq_build(ov[UI_MUSIC]);     // 28-bar radial LED Pixel Equalizer on Media
  build_mac(ov[UI_MAC]);
  build_crew(ov[UI_CREW]);          // Pixel Claude + Gemini Split Arc + Rows
  build_controls(ov[UI_CONTROLS]);  // Home controls stack: lights, plugs, air (SWIPE DOWN)
  build_color(ov[UI_COLOR]);        // Lights colour app (palette button on a light card)
  watch_tiles_build(ov[UI_TILES]);  // Dynamic Galaxy Watch-style Tile Carousel + Store (SWIPE RIGHT)
  watch_tiles_set_room(s_view.temperature, s_view.humidity, s_view.pm25, nullptr);

  movie_build(scr, home, CAT_DY);  // above the screens, below the toast
  movie_set_on_change([] {
    if (movie_active()) {
      hold_confirm_cancel();
      close_to_home(false);
    } else if (s_screen == UI_HOME) {
      open_screen(UI_MAC, 0, 0, false);  // film over: back to the v2 home, not the legacy Pumpkin home
    }
    update_face();
  });
  build_toast();
  chonk_popin_init();
  chonk_popin_set_on_tap(popin_tapped);
  hold_confirm_set_hint([](const char *t) { show_toast(t, true); });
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
  lv_timer_create(button_tick_cb, 20, nullptr);

#if !HB_HAS_SECRETS
  ui_on_status("No secrets.h", false);
#endif
}
