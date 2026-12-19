// Animated character face. See face.h for the overview.
//
// Pipeline, once per timer tick (~60 Hz state, display refresh caps at ~33 fps):
//   1. pick target Shape  = base mood (home state, time of day) overridden by the active reaction
//   2. spring the current Shape toward it, add blink / gaze / breathing
//   3. turn it into a FrameGeom (integer draw list) and, if it differs from the last one,
//      invalidate the union of the old and new bounding boxes (three small regions)
//   4. the DRAW_MAIN handler paints the FrameGeom: glow, eye, sparkle, black lids, extras
//
// Pure LVGL + libc (no Arduino calls) so the desktop simulator can render it.
#include "face.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include "fonts/hb_fonts.h"
#include "board/lcd_config.h"
#include "cat.h"

#ifdef ARDUINO
#include <Arduino.h>
#define FACE_LOG(...) Serial.printf(__VA_ARGS__)
#else
#define FACE_LOG(...) printf(__VA_ARGS__)
#endif

// ---------- tuning ----------

// Tilt -> gaze. The UI is rotated (HB_ROTATION) in the flush, so the IMU axes don't line up
// with the screen; flip these if the eyes look the wrong way when you tilt the board.
// Signs below are for 270; at 90 the screen is turned 180 degrees, so both flip.
#if HB_ROTATION == 90
#define FACE_TILT_ROT_SIGN (-1.0f)
#else
#define FACE_TILT_ROT_SIGN (1.0f)
#endif
#ifndef FACE_TILT_SWAP_XY
#define FACE_TILT_SWAP_XY 1
#endif
#ifndef FACE_TILT_X_SIGN
#define FACE_TILT_X_SIGN (-1.0f)
#endif
#ifndef FACE_TILT_Y_SIGN
#define FACE_TILT_Y_SIGN (1.0f)
#endif
#define FACE_TILT_DEADZONE 0.10f  // g; below this the eyes wander on their own
#define FACE_SHAKE_JOLT 1.10f     // per-sample jolt that counts as a shake (raise-to-wake is 0.35)
#define FACE_PM25_BAD 75          // worried above this (same threshold as the red air colour)
#define FACE_NIGHT_START 23       // sleepy from 23:00 ...
#define FACE_NIGHT_END 6          // ... to 06:00

#define TICK_MS 16
#define EYE_GAP 60   // px between the eyes
#define FACE_Y (-28) // eye line relative to screen centre
#define GAZE_X 40
#define GAZE_Y 28
#define GLOW1 6      // inner glow ring
#define EYE_SCALE 1.14f  // all eye sizes below are for a 104x136 neutral eye
#define GLOW2 14     // outer glow ring

static const uint32_t COL_CYAN = 0x3DE6FF;
static const uint32_t COL_SLEEPY = 0x2BB3D9;
static const uint32_t COL_WORRY = 0x7AB8FF;
static const uint32_t COL_LOVE = 0xFF5FA2;
static const uint32_t COL_DIZZY = 0xB69CFF;
static const uint32_t COL_BLUSH = 0xFF6FA8;

// ---------- shape model ----------

struct EyeShape {
  float w, h, r;   // size and corner radius
  float lid;       // top eyelid coverage 0..1
  float slant;     // >0 outer corner lower (sad, sleepy), <0 inner corner lower (stern)
  float cut;       // bottom cut 0..1: the happy "^" arch
  float dx, dy;    // per-eye offset (head tilt)
  float closed;    // 0..1 crossfade to a closed "U" eye
};

struct Shape {
  EyeShape e[2];   // 0 = left, 1 = right
  float mouth_o;   // round mouth 0..1
  float smile;     // smile arc 0..1
  float blush;     // 0..1
  float heart;     // 0..1 heart eyes
  float spiral;    // 0..1 dizzy spiral eyes
  float zzz;       // 0..1 floating z's
  float cr, cg, cb;
};

static const EyeShape EYE_NEUTRAL = {104, 136, 38, 0, 0, 0, 0, 0, 0};

static void set_col(Shape &s, uint32_t c) {
  s.cr = (c >> 16) & 0xFF;
  s.cg = (c >> 8) & 0xFF;
  s.cb = c & 0xFF;
}

static void both(Shape &s, const EyeShape &e) { s.e[0] = s.e[1] = e; }

static void mood_shape(FaceMood m, Shape &s) {
  memset(&s, 0, sizeof s);
  both(s, EYE_NEUTRAL);
  set_col(s, COL_CYAN);
  EyeShape e = EYE_NEUTRAL;
  switch (m) {
    case FaceMood::Neutral: break;
    case FaceMood::Happy:
      e.w = 114, e.h = 126, e.r = 46, e.cut = 0.55f, e.dy = -4;
      both(s, e);
      s.smile = 0.8f, s.blush = 0.3f;
      break;
    case FaceMood::Sleepy:
      e.h = 126, e.lid = 0.5f, e.slant = 0.28f, e.dy = 8;
      both(s, e);
      set_col(s, COL_SLEEPY);
      break;
    case FaceMood::Worried:
      e.w = 98, e.h = 124, e.lid = 0.26f, e.slant = 0.75f, e.dy = 6;
      both(s, e);
      s.mouth_o = 0.12f;
      set_col(s, COL_WORRY);
      break;
    case FaceMood::Surprised:
      e.w = 118, e.h = 152, e.r = 58, e.dy = -6;
      both(s, e);
      s.mouth_o = 0.55f;
      break;
    case FaceMood::Curious:
      s.e[0] = {114, 156, 42, 0, 0, 0, 0, -10, 0};
      s.e[1] = {96, 112, 34, 0.24f, -0.15f, 0, 0, 6, 0};
      break;
    case FaceMood::Love:
      e.w = 56, e.h = 56, e.r = 28;
      both(s, e);
      s.heart = 1, s.blush = 0.8f, s.smile = 0.7f;
      set_col(s, COL_LOVE);
      break;
    case FaceMood::Dizzy:
      e.w = 48, e.h = 48, e.r = 24;
      both(s, e);
      s.spiral = 1, s.mouth_o = 0.22f;
      set_col(s, COL_DIZZY);
      break;
    case FaceMood::Asleep:
      e.h = 40, e.r = 20, e.dy = 16, e.closed = 1;
      both(s, e);
      s.zzz = 1;
      set_col(s, COL_SLEEPY);
      break;
  }
}

// Extras a reaction sets directly (not spring-smoothed).
struct Extra {
  float y_off;          // whole-face bounce
  bool gaze_set;        // reaction steers the eyes
  float gx, gy;
  float talk;           // 0..1 extra mouth opening
};

// ---------- state ----------

static lv_obj_t *s_obj, *s_bubble, *s_bubble_lbl;
static lv_timer_t *s_timer;
static bool s_visible;

static Shape s_cur;
static bool s_cur_init;
static uint32_t s_last_tick;

static FaceMood s_debug_mood = FaceMood::Neutral;
static bool s_debug_mood_set;

static FaceReaction s_react = FaceReaction::None;
static uint32_t s_react_t0, s_react_len;
static uint32_t s_last_event;      // last reaction or touch (idle behaviours wait for quiet)
static uint32_t s_next_idle;

// blink
static uint32_t s_blink_t0, s_next_blink;
static bool s_blinking, s_double_blink;
static uint16_t s_blink_close = 70, s_blink_open = 120;

// gaze
static float s_gx, s_gy;           // current
static float s_sx, s_sy;           // saccade target
static uint32_t s_next_saccade;
static bool s_touching;
static float s_tx, s_ty;           // touch gaze target

// imu
static float s_tilt_x, s_tilt_y;   // smoothed, screen-aligned, relative to the resting pose
static float s_rest_x, s_rest_y;   // slow average: how the board usually sits (flat, on a stand...)
static bool s_tilt_valid;
static uint32_t s_last_shake;
static uint8_t s_shake_count;

// home state
static bool s_asleep;              // eyes closed with z's (screen was off, or dim at night)
static bool s_dimmed;
static bool s_air_bad, s_offline;
static time_t s_goodnight_until;
static bool s_have_snapshot;
static bool s_mac_hot;             // the Mac is running hot: worried, looking down
static uint32_t s_lookup_until;    // door just opened: look up toward it
static bool s_look_on;             // ui.cpp steers the gaze (scene wheel)
static float s_lx, s_ly;
static bool s_prev_door;
static int s_prev_lights_on;
static uint8_t s_pet_count;
static uint32_t s_last_pet;

// speech bubble
static uint32_t s_bubble_until, s_talk_until;
static float s_bubble_lift;        // face moves up while the bubble shows

// fps log
static uint32_t s_mon_frames, s_mon_time, s_mon_px, s_mon_t0;
static uint32_t s_mon_sec_t0, s_mon_sec_frames, s_mon_peak;  // busiest 1 s = animation frame rate

// ---------- small helpers ----------

static uint32_t s_rng = 0x9E3779B9u;
static uint32_t rnd() {
  s_rng ^= s_rng << 13;
  s_rng ^= s_rng >> 17;
  s_rng ^= s_rng << 5;
  return s_rng;
}
static int rnd_range(int lo, int hi) { return lo + (int)(rnd() % (uint32_t)(hi - lo + 1)); }
static float rndf(float lo, float hi) { return lo + (hi - lo) * (rnd() & 0xFFFF) / 65535.0f; }

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static float smooth01(float t) {
  t = clampf(t, 0, 1);
  return t * t * (3 - 2 * t);
}
// Fraction of time into [a, b) of the reaction, 0..1.
static float seg(uint32_t t, uint32_t a, uint32_t b) { return clampf((float)((int32_t)t - (int32_t)a) / (b - a), 0, 1); }

static void spring(float &v, float target, float k) { v += (target - v) * k; }

static void spring_shape(Shape &c, const Shape &t, float k) {
  const float *tp = (const float *)&t;
  float *cp = (float *)&c;
  for (size_t i = 0; i < sizeof(Shape) / sizeof(float); i++) cp[i] += (tp[i] - cp[i]) * k;
}

static bool night_now() {
  time_t now = time(nullptr);
  if (now < 1700000000) return false;  // clock not synced yet
  struct tm tm;
  localtime_r(&now, &tm);
  return tm.tm_hour >= FACE_NIGHT_START || tm.tm_hour < FACE_NIGHT_END;
}

static bool goodnight_active() {
  if (!s_goodnight_until) return false;
  time_t now = time(nullptr);
  if (now >= s_goodnight_until) s_goodnight_until = 0;
  return s_goodnight_until != 0;
}

static void touch_event() { s_last_event = lv_tick_get(); }

// ---------- reactions ----------

static uint32_t reaction_len(FaceReaction r) {
  switch (r) {
    case FaceReaction::Pet: return 1600;
    case FaceReaction::Love: return 2800;
    case FaceReaction::Surprise: return 1500;
    case FaceReaction::Dizzy: return 3000;
    case FaceReaction::Yawn: return 2600;
    case FaceReaction::LookAround: return 2600;
    case FaceReaction::Curious: return 2200;
    case FaceReaction::Wake: return 2400;
    case FaceReaction::Worry: return 2400;
    case FaceReaction::Cheer: return 1800;
    default: return 0;
  }
}

static void start_blink(bool slow);

void face_react(FaceReaction r) {
  // A wake-up or dizzy spell isn't interrupted by smaller things.
  if (s_react == FaceReaction::Dizzy && r != FaceReaction::Dizzy) return;
  s_react = r;
  s_react_t0 = lv_tick_get();
  s_react_len = reaction_len(r);
  s_last_event = s_react_t0;
#if HB_CAT
  // The cat's art has fewer moves than the eyes: map each reaction to a clip.
  static const char *const CLIP[] = {nullptr, "happy", "happy", "ear", "ear", "blink", nullptr, "ear", "blink", "ear", "happy"};
  if ((size_t)r < sizeof CLIP / sizeof CLIP[0] && CLIP[(size_t)r]) cat_play(CLIP[(size_t)r]);
#endif
}

// Reaction keyframes: override the target shape for t ms into the reaction.
static void apply_reaction(uint32_t t, Shape &s, Extra &x) {
  switch (s_react) {
    case FaceReaction::Pet: {
      mood_shape(FaceMood::Happy, s);
      s.blush = 0.95f;
      s.smile = 1;
      float bounce = fabsf(sinf(t * 3.14159f / 260.0f)) * (1 - seg(t, 0, 1300));
      x.y_off = -12 * bounce;
      break;
    }
    case FaceReaction::Cheer:
      mood_shape(FaceMood::Happy, s);
      x.y_off = -10 * fabsf(sinf(t * 3.14159f / 300.0f)) * (1 - seg(t, 0, 1500));
      break;
    case FaceReaction::Love:
      mood_shape(FaceMood::Love, s);
      x.y_off = -4 * sinf(t * 6.283f / 700.0f);
      break;
    case FaceReaction::Surprise:
      mood_shape(FaceMood::Surprised, s);
      x.y_off = t < 220 ? -16 * sinf(t * 3.14159f / 220.0f) : 0;
      break;
    case FaceReaction::Dizzy:
      mood_shape(FaceMood::Dizzy, s);
      x.y_off = 5 * sinf(t * 6.283f / 600.0f);
      x.gaze_set = true;
      x.gx = 10 * sinf(t * 6.283f / 900.0f);
      x.gy = 6 * cosf(t * 6.283f / 900.0f);
      break;
    case FaceReaction::Yawn: {
      mood_shape(FaceMood::Sleepy, s);
      float open = sinf(seg(t, 200, 2000) * 3.14159f);
      for (auto &e : s.e) {
        e.lid = lerpf(0.5f, 0.78f, open);
        e.h = lerpf(126, 140, open);
      }
      s.mouth_o = open;
      x.y_off = -6 * open;
      break;
    }
    case FaceReaction::LookAround:
      mood_shape(FaceMood::Neutral, s);
      x.gaze_set = true;
      if (t < 800) x.gx = -GAZE_X, x.gy = -4;
      else if (t < 1700) x.gx = GAZE_X, x.gy = -4;
      else x.gx = 0, x.gy = -GAZE_Y * 0.6f;
      break;
    case FaceReaction::Curious:
      mood_shape(FaceMood::Curious, s);
      x.gaze_set = true;
      x.gx = 18, x.gy = -12;
      break;
    case FaceReaction::Wake:
      if (t < 500) {
        mood_shape(FaceMood::Asleep, s);
      } else if (t < 1000) {  // stretch tall
        mood_shape(FaceMood::Neutral, s);
        for (auto &e : s.e) e.w = 90, e.h = 162, e.lid = 0.3f;
        s.mouth_o = 0.5f;
        x.y_off = -8;
      } else if (t < 1450) {  // squash
        mood_shape(FaceMood::Neutral, s);
        for (auto &e : s.e) e.w = 126, e.h = 110;
        s.mouth_o = 0.2f;
      } else {
        mood_shape(FaceMood::Neutral, s);
      }
      break;
    case FaceReaction::Worry:
      mood_shape(FaceMood::Worried, s);
      x.gaze_set = true;
      x.gx = 8 * sinf(t * 6.283f / 500.0f);
      x.gy = 10;
      break;
    default: break;
  }
}

// ---------- base mood ----------

static FaceMood base_mood() {
  if (s_debug_mood_set) return s_debug_mood;
  if (s_asleep) return FaceMood::Asleep;
  if (s_air_bad || s_mac_hot) return FaceMood::Worried;
  if (goodnight_active() || night_now() || s_dimmed) return FaceMood::Sleepy;
  if (s_offline) return FaceMood::Worried;
  return FaceMood::Neutral;
}

// ---------- blink ----------

static void start_blink(bool slow) {
  s_blinking = true;
  s_blink_t0 = lv_tick_get();
  s_blink_close = slow ? 150 : 70;
  s_blink_open = slow ? 280 : 120;
#if HB_CAT
  cat_play("blink");
#endif
}

static float blink_open(uint32_t now) {
  if (!s_blinking) return 1;
  uint32_t t = now - s_blink_t0;
  const uint32_t hold = 40;
  if (t < s_blink_close) return 1 - smooth01((float)t / s_blink_close);
  if (t < s_blink_close + hold) return 0;
  t -= s_blink_close + hold;
  if (t < s_blink_open) return smooth01((float)t / s_blink_open);
  s_blinking = false;
  if (s_double_blink) {
    s_double_blink = false;
    s_next_blink = now + 120;
  } else {
    s_next_blink = now + rnd_range(2200, 5800);
    s_double_blink = rnd_range(0, 99) < 18;
  }
  return 1;
}

// ---------- geometry ----------

struct EyeGeom {
  lv_area_t eye;        // core rect (local coords)
  int16_t radius;
  uint8_t eye_opa;
  lv_area_t spark;
  uint8_t spark_opa;
  uint8_t has_lid, has_cut;
  lv_point_t lid[4];
  lv_area_t cut;
  uint8_t closed_opa;   // "U" closed-eye arc
  lv_point_t closed_c;
  int16_t closed_r;
  uint8_t heart_opa;
  int16_t hx, hy, hs;
  uint8_t spiral_opa;
  int16_t sx, sy, srot;
  uint8_t blush_opa;
  lv_area_t blush;
};

struct FrameGeom {
  EyeGeom e[2];
  lv_color_t col;
  uint8_t smile_opa;
  lv_point_t smile_c;
  int16_t smile_r;
  uint8_t mouth_opa;
  lv_area_t mouth;
  uint8_t zzz_opa[3];
  lv_point_t zzz[3];
};

static FrameGeom s_geom, s_prev_geom;
static lv_area_t s_prev_box[3];
static bool s_prev_box_valid;

static void area_set(lv_area_t &a, float cx, float cy, float w, float h) {
  a.x1 = (lv_coord_t)lroundf(cx - w / 2);
  a.y1 = (lv_coord_t)lroundf(cy - h / 2);
  a.x2 = (lv_coord_t)lroundf(cx + w / 2) - 1;
  a.y2 = (lv_coord_t)lroundf(cy + h / 2) - 1;
}

static void box_add(lv_area_t &box, bool &init, const lv_area_t &a, int grow) {
  lv_area_t g = {(lv_coord_t)(a.x1 - grow), (lv_coord_t)(a.y1 - grow), (lv_coord_t)(a.x2 + grow),
                 (lv_coord_t)(a.y2 + grow)};
  if (!init) {
    box = g;
    init = true;
  } else {
    _lv_area_join(&box, &box, &g);
  }
}

static uint8_t opa8(float v) { return (uint8_t)clampf(v * 255.0f, 0, 255); }

static void build_geom(const Shape &s, float open, const Extra &x, uint32_t now, FrameGeom &g, lv_area_t box[3]) {
  memset(&g, 0, sizeof g);
  const float W = lv_obj_get_width(s_obj), H = lv_obj_get_height(s_obj);
  const float cx = W / 2 + s_gx, cy = H / 2 + FACE_Y + s_gy * 0.9f + x.y_off - s_bubble_lift;
  g.col = lv_color_make((uint8_t)s.cr, (uint8_t)s.cg, (uint8_t)s.cb);
  const float shape_opa = (1 - s.heart) * (1 - s.spiral);
  bool init[3] = {false, false, false};

  for (int i = 0; i < 2; i++) {
    const EyeShape &e = s.e[i];
    EyeGeom &eg = g.e[i];
    const float side = i == 0 ? -1.0f : 1.0f;
    // A touch of perspective: the eye on the side we look toward grows a little.
    const float persp = 1 + side * (s_gx / GAZE_X) * 0.06f;
    const float w = e.w * EYE_SCALE * persp * (1 + 0.08f * (1 - open));
    const float h_full = e.h * EYE_SCALE * persp;
    const float h = fmaxf(8, h_full * open * (1 - 0.8f * e.closed));
    const float ex = cx + side * (EYE_GAP / 2 + 52 * EYE_SCALE) + e.dx;
    const float ey = cy + e.dy;
    area_set(eg.eye, ex, ey, w, h);
    eg.radius = (lv_coord_t)fminf(e.r * EYE_SCALE, fminf(w, h) / 2);
    eg.eye_opa = opa8(shape_opa * (1 - e.closed));
    box_add(box[i], init[i], eg.eye, GLOW2 + 2);

    // Sparkle highlight, parallax with the gaze.
    if (h > 40 && e.cut < 0.4f) {
      area_set(eg.spark, ex - w * 0.2f + s_gx * 0.15f, ey - h * 0.24f + s_gy * 0.1f, 16, 16);
      eg.spark_opa = opa8(0.85f * shape_opa * smooth01((h - 40) / 30) * (1 - e.closed));
    }

    // Top eyelid: a black quad whose lower edge is slanted.
    const float lid = clampf(e.lid, 0, 1);
    if (lid > 0.01f && eg.eye_opa) {
      eg.has_lid = 1;
      const float top = ey - h / 2;
      const float outer = top + (lid + e.slant * 0.22f) * h;
      const float inner = top + (lid - e.slant * 0.22f) * h;
      const float yl = i == 0 ? outer : inner, yr = i == 0 ? inner : outer;
      const int m = GLOW2 + 2;
      eg.lid[0] = {(lv_coord_t)(eg.eye.x1 - m), (lv_coord_t)(eg.eye.y1 - m)};
      eg.lid[1] = {(lv_coord_t)(eg.eye.x2 + m), (lv_coord_t)(eg.eye.y1 - m)};
      eg.lid[2] = {(lv_coord_t)(eg.eye.x2 + m), (lv_coord_t)lroundf(yr)};
      eg.lid[3] = {(lv_coord_t)(eg.eye.x1 - m), (lv_coord_t)lroundf(yl)};
    }
    // Bottom cut: a wide black ellipse rising from below makes the happy arch.
    if (e.cut > 0.01f && eg.eye_opa) {
      eg.has_cut = 1;
      const float cut_top = ey + h / 2 - e.cut * h;
      area_set(eg.cut, ex, cut_top + h * 0.75f, w * 1.7f, h * 1.5f);
    }
    // Closed eye: a soft "U" (like a sleeping smile).
    if (e.closed > 0.02f) {
      eg.closed_opa = opa8(e.closed * shape_opa);
      eg.closed_r = 34;
      eg.closed_c = {(lv_coord_t)lroundf(ex), (lv_coord_t)lroundf(ey - 22)};
      lv_area_t a = {(lv_coord_t)(ex - 40), (lv_coord_t)(ey - 22), (lv_coord_t)(ex + 40), (lv_coord_t)(ey + 18)};
      box_add(box[i], init[i], a, 4);
    }
    if (s.heart > 0.02f) {
      const float pulse = 1 + 0.07f * sinf(now * 6.283f / 650.0f);
      eg.heart_opa = opa8(s.heart);
      eg.hx = (int16_t)ex, eg.hy = (int16_t)ey, eg.hs = (int16_t)(50 * s.heart * pulse);
      lv_area_t a = {(lv_coord_t)(ex - 62), (lv_coord_t)(ey - 50), (lv_coord_t)(ex + 62), (lv_coord_t)(ey + 62)};
      box_add(box[i], init[i], a, 2);
    }
    if (s.spiral > 0.02f) {
      eg.spiral_opa = opa8(s.spiral);
      eg.sx = (int16_t)ex, eg.sy = (int16_t)ey;
      eg.srot = (int16_t)((now * 360 / 900) % 360);
      if (i == 1) eg.srot = 360 - eg.srot;
      lv_area_t a = {(lv_coord_t)(ex - 46), (lv_coord_t)(ey - 46), (lv_coord_t)(ex + 46), (lv_coord_t)(ey + 46)};
      box_add(box[i], init[i], a, 2);
    }
    if (s.blush > 0.02f) {
      eg.blush_opa = opa8(s.blush * 0.45f);
      area_set(eg.blush, ex + side * 16, ey + 78, 60, 24);
      box_add(box[i], init[i], eg.blush, 1);
    }
  }

  // Mouth: a smile arc and/or a round "o" (surprise, yawn, talking).
  const float my = cy + 112;
  const float mo = clampf(s.mouth_o + x.talk, 0, 1);
  if (s.smile > 0.02f && mo < 0.5f) {
    g.smile_opa = opa8(s.smile * (1 - mo * 2));
    g.smile_r = 24;
    g.smile_c = {(lv_coord_t)lroundf(cx), (lv_coord_t)lroundf(my - 22)};
    lv_area_t a = {(lv_coord_t)(cx - 30), (lv_coord_t)(my - 10), (lv_coord_t)(cx + 30), (lv_coord_t)(my + 8)};
    box_add(box[2], init[2], a, 2);
  }
  if (mo > 0.03f) {
    g.mouth_opa = opa8(clampf(mo * 4, 0, 1) * 0.9f);
    area_set(g.mouth, cx, my, 16 + 22 * mo, 8 + 34 * mo);
    box_add(box[2], init[2], g.mouth, 2);
  }
  // Floating z's while asleep.
  if (s.zzz > 0.05f) {
    for (int k = 0; k < 3; k++) {
      float ph = fmodf(now / 2600.0f + k / 3.0f, 1.0f);
      g.zzz_opa[k] = opa8(s.zzz * sinf(ph * 3.14159f));
      g.zzz[k] = {(lv_coord_t)(cx + 96 + ph * 40), (lv_coord_t)(cy - 50 - ph * 100)};
      lv_area_t a = {(lv_coord_t)(g.zzz[k].x - 4), (lv_coord_t)(g.zzz[k].y - 4), (lv_coord_t)(g.zzz[k].x + 40),
                     (lv_coord_t)(g.zzz[k].y + 40)};
      box_add(box[1], init[1], a, 0);
    }
  }
  for (int i = 0; i < 3; i++)
    if (!init[i]) box[i] = {0, 0, -1, -1};
}

// ---------- drawing ----------

static void draw_heart(lv_draw_ctx_t *ctx, int x, int y, int s, lv_color_t c, lv_opa_t opa) {
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = c;
  d.bg_opa = opa;
  d.radius = LV_RADIUS_CIRCLE;
  const int r = s * 52 / 100;
  for (int k = -1; k <= 1; k += 2) {
    const int ccx = x + k * s * 48 / 100, ccy = y - s * 20 / 100;
    lv_area_t a = {(lv_coord_t)(ccx - r), (lv_coord_t)(ccy - r), (lv_coord_t)(ccx + r), (lv_coord_t)(ccy + r)};
    lv_draw_rect(ctx, &d, &a);
  }
  lv_point_t p[3] = {{(lv_coord_t)(x - s * 97 / 100), (lv_coord_t)(y - s * 4 / 100)},
                     {(lv_coord_t)(x + s * 97 / 100), (lv_coord_t)(y - s * 4 / 100)},
                     {(lv_coord_t)x, (lv_coord_t)(y + s)}};
  d.radius = 0;
  lv_draw_polygon(ctx, &d, p, 3);
}

static void offset_area(lv_area_t &a, int ox, int oy) {
  a.x1 += ox, a.x2 += ox, a.y1 += oy, a.y2 += oy;
}

static void draw_cb(lv_event_t *ev) {
#if HB_CAT
  return;  // the cat draws itself (cat.cpp)
#endif
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(ev);
  const FrameGeom &g = s_geom;
  const int ox = s_obj->coords.x1, oy = s_obj->coords.y1;
  lv_draw_rect_dsc_t d;

  for (int i = 0; i < 2; i++) {
    const EyeGeom &e = g.e[i];
    if (e.eye_opa) {
      lv_draw_rect_dsc_init(&d);
      d.bg_color = g.col;
      // Glow: two soft rings around the eye (cheap stand-in for a blurred shadow). Drawn as
      // borders, not filled rects, so only the ring pixels are blended: filled layers under
      // the eye tripled the render time on the board.
      d.bg_opa = LV_OPA_TRANSP;
      d.border_color = g.col;
      d.border_side = LV_BORDER_SIDE_FULL;
      const int grow[2] = {GLOW2, GLOW1};
      const lv_opa_t gopa[2] = {28, 80};
      for (int k = 0; k < 2; k++) {
        lv_area_t a = e.eye;
        offset_area(a, ox, oy);
        lv_area_increase(&a, grow[k], grow[k]);
        d.radius = e.radius + grow[k];
        d.border_width = k == 0 ? GLOW2 - GLOW1 : GLOW1;
        d.border_opa = (lv_opa_t)(gopa[k] * e.eye_opa / 255);
        lv_draw_rect(ctx, &d, &a);
      }
      d.border_width = 0;
      lv_area_t a = e.eye;
      offset_area(a, ox, oy);
      d.radius = e.radius;
      d.bg_opa = e.eye_opa;
      lv_draw_rect(ctx, &d, &a);
      if (e.spark_opa) {
        lv_area_t s = e.spark;
        offset_area(s, ox, oy);
        d.bg_color = lv_color_white();
        d.bg_opa = e.spark_opa;
        d.radius = LV_RADIUS_CIRCLE;
        lv_draw_rect(ctx, &d, &s);
      }
      // Lids are true black: on AMOLED they're "off" pixels, so they cut the glow too.
      lv_draw_rect_dsc_init(&d);
      d.bg_color = lv_color_black();
      d.bg_opa = LV_OPA_COVER;
      if (e.has_lid) {
        lv_point_t p[4];
        for (int k = 0; k < 4; k++) p[k] = {(lv_coord_t)(e.lid[k].x + ox), (lv_coord_t)(e.lid[k].y + oy)};
        lv_draw_polygon(ctx, &d, p, 4);
      }
      if (e.has_cut) {
        lv_area_t c = e.cut;
        offset_area(c, ox, oy);
        d.radius = LV_RADIUS_CIRCLE;
        lv_draw_rect(ctx, &d, &c);
      }
    }
    if (e.closed_opa) {
      lv_draw_arc_dsc_t ad;
      lv_draw_arc_dsc_init(&ad);
      ad.color = g.col;
      ad.opa = e.closed_opa;
      ad.width = 9;
      ad.rounded = 1;
      lv_point_t c = {(lv_coord_t)(e.closed_c.x + ox), (lv_coord_t)(e.closed_c.y + oy)};
      lv_draw_arc(ctx, &ad, &c, e.closed_r, 30, 150);
    }
    if (e.heart_opa) draw_heart(ctx, e.hx + ox, e.hy + oy, e.hs, g.col, e.heart_opa);
    if (e.spiral_opa) {
      lv_draw_arc_dsc_t ad;
      lv_draw_arc_dsc_init(&ad);
      ad.color = g.col;
      ad.opa = e.spiral_opa;
      ad.width = 7;
      ad.rounded = 1;
      lv_point_t c = {(lv_coord_t)(e.sx + ox), (lv_coord_t)(e.sy + oy)};
      for (int k = 0; k < 3; k++) {
        int st = (e.srot + k * 120) % 360;
        lv_draw_arc(ctx, &ad, &c, 10 + k * 13, st, (st + 250) % 360);
      }
    }
    if (e.blush_opa) {
      lv_draw_rect_dsc_init(&d);
      d.bg_color = lv_color_hex(COL_BLUSH);
      d.bg_opa = e.blush_opa;
      d.radius = LV_RADIUS_CIRCLE;
      lv_area_t b = e.blush;
      offset_area(b, ox, oy);
      lv_draw_rect(ctx, &d, &b);
    }
  }

  if (g.smile_opa) {
    lv_draw_arc_dsc_t ad;
    lv_draw_arc_dsc_init(&ad);
    ad.color = g.col;
    ad.opa = g.smile_opa;
    ad.width = 7;
    ad.rounded = 1;
    lv_point_t c = {(lv_coord_t)(g.smile_c.x + ox), (lv_coord_t)(g.smile_c.y + oy)};
    lv_draw_arc(ctx, &ad, &c, g.smile_r, 35, 145);
  }
  if (g.mouth_opa) {
    lv_draw_rect_dsc_init(&d);
    d.bg_color = g.col;
    d.bg_opa = g.mouth_opa;
    d.radius = LV_RADIUS_CIRCLE;
    lv_area_t m = g.mouth;
    offset_area(m, ox, oy);
    lv_draw_rect(ctx, &d, &m);
  }
  for (int k = 0; k < 3; k++) {
    if (!g.zzz_opa[k]) continue;
    lv_draw_label_dsc_t ld;
    lv_draw_label_dsc_init(&ld);
    ld.color = g.col;
    ld.opa = g.zzz_opa[k];
    // Each z grows as it floats up.
    const int rise = (lv_coord_t)(s_obj ? lv_obj_get_height(s_obj) / 2 + FACE_Y : 0) - g.zzz[k].y;
    ld.font = rise < 90 ? &hb_inter_20 : rise < 120 ? &hb_inter_24 : &hb_inter_32;
    lv_area_t a = {(lv_coord_t)(g.zzz[k].x + ox), (lv_coord_t)(g.zzz[k].y + oy), (lv_coord_t)(g.zzz[k].x + ox + 36),
                   (lv_coord_t)(g.zzz[k].y + oy + 36)};
    lv_draw_label(ctx, &ld, &a, "z", nullptr);
  }
}

// ---------- per-tick update ----------

static void invalidate_local(const lv_area_t &a) {
  if (a.x2 < a.x1) return;
  lv_area_t abs = a;
  offset_area(abs, s_obj->coords.x1, s_obj->coords.y1);
  lv_obj_invalidate_area(s_obj, &abs);
}

static void update_bubble(uint32_t now) {
  bool show = s_bubble_until && (int32_t)(now - s_bubble_until) < 0;
  spring(s_bubble_lift, show ? 22.0f : 0.0f, 0.12f);
  if (!show && s_bubble_until) {
    s_bubble_until = 0;
    lv_obj_fade_out(s_bubble, 250, 0);
  }
}

static void idle_behaviour(uint32_t now) {
  if (s_react != FaceReaction::None || s_touching || s_asleep) return;
  if ((int32_t)(now - s_next_idle) < 0) return;
  s_next_idle = now + rnd_range(9000, 20000);
  if (now - s_last_event < 6000) return;
  const bool drowsy = base_mood() == FaceMood::Sleepy;
  int r = rnd_range(0, 99);
  if (drowsy) {
    if (r < 55) face_react(FaceReaction::Yawn);
    else if (r < 75) face_react(FaceReaction::LookAround);
    else start_blink(true);
  } else {
    if (r < 35) face_react(FaceReaction::LookAround);
    else if (r < 55) face_react(FaceReaction::Curious);
    else if (r < 67) face_react(FaceReaction::Yawn);
    else if (r < 80) face_react(FaceReaction::Cheer);
    else {
      start_blink(false);
      s_double_blink = true;
    }
  }
}

static void tick_cb(lv_timer_t *) {
  const uint32_t now = lv_tick_get();
  float dt = (now - s_last_tick) / 1000.0f;
  s_last_tick = now;
  dt = clampf(dt, 0.001f, 0.1f);

  // Pending shake: one strong jolt = surprise, several = dizzy.
  if (s_shake_count && now - s_last_shake > 650) {
    if (s_shake_count >= 3) face_react(FaceReaction::Dizzy);
    else face_react(FaceReaction::Surprise);
    s_shake_count = 0;
  }
  idle_behaviour(now);

  // 1. target
  Shape target;
  Extra x = {};
  mood_shape(base_mood(), target);
  if (s_react != FaceReaction::None) {
    uint32_t t = now - s_react_t0;
    if (t >= s_react_len) {
      if (s_react == FaceReaction::Wake) {
        start_blink(false);
        s_double_blink = true;
      }
      s_react = FaceReaction::None;
    } else {
      apply_reaction(t, target, x);
    }
  }
  if (now < s_talk_until) x.talk = 0.35f * fabsf(sinf(now * 6.283f / 280.0f));

  // 2. springs
  if (!s_cur_init) {
    s_cur = target;
    s_cur_init = true;
  }
  spring_shape(s_cur, target, 1 - expf(-dt * 11));

  // gaze: touch > reaction > tilt > wandering saccades
  if (!s_blinking && (int32_t)(now - s_next_blink) >= 0 && base_mood() != FaceMood::Asleep && s_cur.spiral < 0.5f)
    start_blink(base_mood() == FaceMood::Sleepy);
  if ((int32_t)(now - s_next_saccade) >= 0) {
    bool far = rnd_range(0, 99) < 35;
    s_sx = far ? rndf(-GAZE_X, GAZE_X) : rndf(-10, 10);
    s_sy = far ? rndf(-GAZE_Y, GAZE_Y) * 0.7f : rndf(-6, 6);
    s_next_saccade = now + rnd_range(900, 3200);
  }
  float gx = s_sx, gy = s_sy, rate = 20;
  if (s_look_on) {
    gx = s_lx * GAZE_X, gy = s_ly * GAZE_Y, rate = 16;
  } else if (s_touching) {
    gx = s_tx, gy = s_ty, rate = 14;
  } else if (x.gaze_set) {
    gx = x.gx, gy = x.gy, rate = 12;
  } else if ((int32_t)(now - s_lookup_until) < 0) {
    gx = 0, gy = -GAZE_Y, rate = 10;
  } else if (s_mac_hot) {
    gx = s_sx * 0.3f, gy = GAZE_Y * 0.85f, rate = 6;
  } else if (s_tilt_valid && (fabsf(s_tilt_x) > FACE_TILT_DEADZONE || fabsf(s_tilt_y) > FACE_TILT_DEADZONE)) {
    gx = clampf(s_tilt_x * 110, -GAZE_X, GAZE_X);
    gy = clampf(s_tilt_y * 90, -GAZE_Y, GAZE_Y);
    rate = 8;
  }
  if (base_mood() == FaceMood::Asleep) gx = gy = 0;
  spring(s_gx, gx, 1 - expf(-dt * rate));
  spring(s_gy, gy, 1 - expf(-dt * rate));

  update_bubble(now);

#if HB_CAT
  blink_open(now);  // advances the blink state machine (double blinks)
  cat_set_base(base_mood() == FaceMood::Asleep ? "sleep" : "idle");
  cat_set_gaze(s_gx / GAZE_X, s_gy / GAZE_Y);
  return;
#endif

  // 3. geometry + dirty regions
  lv_area_t box[3];
  build_geom(s_cur, blink_open(now), x, now, s_geom, box);
  if (s_prev_box_valid && !memcmp(&s_geom, &s_prev_geom, sizeof s_geom)) return;
  for (int i = 0; i < 3; i++) {
    if (s_prev_box_valid && s_prev_box[i].x2 >= s_prev_box[i].x1) {
      if (box[i].x2 >= box[i].x1) {
        lv_area_t u;
        _lv_area_join(&u, &box[i], &s_prev_box[i]);
        invalidate_local(u);
      } else {
        invalidate_local(s_prev_box[i]);
      }
    } else {
      invalidate_local(box[i]);
    }
    s_prev_box[i] = box[i];
  }
  s_prev_box_valid = true;
  s_prev_geom = s_geom;
}

// ---------- fps monitor ----------

static void (*s_prev_monitor)(lv_disp_drv_t *, uint32_t, uint32_t);

static void monitor_cb(lv_disp_drv_t *drv, uint32_t time_ms, uint32_t px) {
  if (s_prev_monitor) s_prev_monitor(drv, time_ms, px);
  if (!s_visible) return;
  s_mon_frames++;
  s_mon_time += time_ms;
  s_mon_px += px;
  uint32_t now = lv_tick_get();
  // A still face draws nothing, so frames/time undercounts; the busiest second is the real
  // frame rate while it animates.
  if (now - s_mon_sec_t0 >= 1000) {
    s_mon_sec_t0 = now;
    s_mon_sec_frames = 0;
  }
  if (++s_mon_sec_frames > s_mon_peak) s_mon_peak = s_mon_sec_frames;
  if (now - s_mon_t0 >= 5000) {
    if (s_mon_frames)
      FACE_LOG("[face] animating at %lu fps (peak 1 s), %lu ms/frame render+flush, %lu px/frame\n",
               (unsigned long)s_mon_peak, (unsigned long)(s_mon_time / s_mon_frames),
               (unsigned long)(s_mon_px / s_mon_frames));
    s_mon_frames = s_mon_time = s_mon_px = s_mon_peak = 0;
    s_mon_t0 = now;
  }
}

// ---------- touch ----------

static void touch_cb(lv_event_t *e) {
  lv_event_code_t code = lv_event_get_code(e);
  lv_indev_t *indev = lv_indev_get_act();
  if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    const float W = lv_obj_get_width(s_obj), H = lv_obj_get_height(s_obj);
    s_tx = clampf((p.x - s_obj->coords.x1 - W / 2) / (W / 2) * GAZE_X * 1.4f, -GAZE_X, GAZE_X);
    s_ty = clampf((p.y - s_obj->coords.y1 - H / 2 - FACE_Y) / (H / 2) * GAZE_Y * 1.4f, -GAZE_Y, GAZE_Y);
    s_touching = true;
    touch_event();
  } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST || code == LV_EVENT_SCROLL_BEGIN) {
    s_touching = false;
  }
}

void face_tap() {
  uint32_t now = lv_tick_get();
  if (s_asleep) {  // tapping a sleeping face wakes it
    s_asleep = false;
    face_react(FaceReaction::Wake);
    return;
  }
  s_pet_count = now - s_last_pet < 1500 ? s_pet_count + 1 : 1;
  s_last_pet = now;
  face_react(s_pet_count >= 3 ? FaceReaction::Love : FaceReaction::Pet);
  s_rng ^= now * 2654435761u;
}

void face_look(bool on, float gx, float gy) {
  s_look_on = on;
  s_lx = clampf(gx, -1, 1), s_ly = clampf(gy, -1, 1);
  if (on) s_touching = false;
}

void face_set_mac_hot(bool hot) {
  if (hot && !s_mac_hot) {
    face_react(FaceReaction::Worry);
    face_say("The Mac is running hot");
  }
  s_mac_hot = hot;
}

lv_obj_t *face_obj() { return s_obj; }

// ---------- public ----------

void face_build(lv_obj_t *tile, int cat_dy) {
  s_obj = lv_obj_create(tile);
  lv_obj_remove_style_all(s_obj);
  lv_obj_set_size(s_obj, LV_PCT(100), LV_PCT(100));
  lv_obj_clear_flag(s_obj, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_obj, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_obj, draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_add_event_cb(s_obj, touch_cb, LV_EVENT_ALL, nullptr);
#if HB_CAT
  cat_build(tile, 0, cat_dy);
#endif

  // Speech bubble.
  s_bubble = lv_obj_create(tile);
  lv_obj_remove_style_all(s_bubble);
  lv_obj_clear_flag(s_bubble, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(s_bubble, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(s_bubble, lv_color_hex(0x15212B), 0);
  lv_obj_set_style_bg_opa(s_bubble, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(s_bubble, lv_color_hex(COL_CYAN), 0);
  lv_obj_set_style_border_opa(s_bubble, LV_OPA_40, 0);
  lv_obj_set_style_border_width(s_bubble, 2, 0);
  lv_obj_set_style_radius(s_bubble, 22, 0);
  lv_obj_set_style_pad_hor(s_bubble, 18, 0);
  lv_obj_set_style_pad_ver(s_bubble, 10, 0);
  lv_obj_align(s_bubble, LV_ALIGN_BOTTOM_MID, 0, -52);
  s_bubble_lbl = lv_label_create(s_bubble);
  lv_obj_set_style_text_font(s_bubble_lbl, &hb_inter_16, 0);
  lv_obj_set_style_text_color(s_bubble_lbl, lv_color_hex(0xE6FBFF), 0);
  lv_obj_set_style_text_align(s_bubble_lbl, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(s_bubble_lbl, LV_LABEL_LONG_WRAP);
  lv_label_set_text(s_bubble_lbl, "");
  lv_obj_add_flag(s_bubble, LV_OBJ_FLAG_HIDDEN);

  lv_disp_t *disp = lv_disp_get_default();
  if (disp && disp->driver->monitor_cb != monitor_cb) {
    s_prev_monitor = disp->driver->monitor_cb;
    disp->driver->monitor_cb = monitor_cb;
  }

  const uint32_t now = lv_tick_get();
  s_last_tick = now;
  s_next_blink = now + 1500;
  s_next_saccade = now + 800;
  s_next_idle = now + 12000;
  s_mon_t0 = now;
  s_timer = lv_timer_create(tick_cb, TICK_MS, nullptr);
  s_visible = true;
  face_react(FaceReaction::Wake);  // boot: open the eyes with a stretch
}

void face_set_visible(bool visible) {
#if HB_CAT
  cat_set_visible(visible);
#endif
  if (visible == s_visible || !s_timer) return;
  s_visible = visible;
  if (visible) {
    s_last_tick = lv_tick_get();
    s_mon_t0 = s_last_tick;
    s_mon_frames = s_mon_time = s_mon_px = 0;
    s_prev_box_valid = false;
    lv_obj_invalidate(s_obj);
    lv_timer_resume(s_timer);
  } else {
    lv_timer_pause(s_timer);
    s_touching = false;
  }
}

void face_screen_axes(float x, float y, float *sx, float *sy) {
  *sx = (FACE_TILT_SWAP_XY ? y : x) * FACE_TILT_X_SIGN * FACE_TILT_ROT_SIGN;
  *sy = (FACE_TILT_SWAP_XY ? x : y) * FACE_TILT_Y_SIGN * FACE_TILT_ROT_SIGN;
}

void face_imu(float x, float y, float z, float jolt) {
  s_rng ^= (uint32_t)(x * 1e6f) ^ ((uint32_t)(z * 1e6f) << 7);
  float sx = FACE_TILT_SWAP_XY ? y : x, sy = FACE_TILT_SWAP_XY ? x : y;
  sx *= FACE_TILT_X_SIGN * FACE_TILT_ROT_SIGN;
  sy *= FACE_TILT_Y_SIGN * FACE_TILT_ROT_SIGN;
  // Look toward a change in tilt, then drift back to centre over a few seconds, so a board
  // that lives upright on a stand doesn't stare at the floor forever.
  if (!s_tilt_valid) {
    s_rest_x = sx, s_rest_y = sy, s_tilt_valid = true;
  } else {
    spring(s_rest_x, sx, 0.025f);  // ~4 s at the 10 Hz IMU tick
    spring(s_rest_y, sy, 0.025f);
  }
  spring(s_tilt_x, sx - s_rest_x, 0.45f);
  spring(s_tilt_y, sy - s_rest_y, 0.45f);
  if (jolt > FACE_SHAKE_JOLT && !s_asleep) {
    uint32_t now = lv_tick_get();
    s_shake_count = now - s_last_shake < 650 ? s_shake_count + 1 : 1;
    s_last_shake = now;
  }
}

void face_on_sleep() {
  s_asleep = true;
  s_react = FaceReaction::None;
  s_shake_count = 0;
  s_cur_init = false;  // snap to closed eyes, no animation while dark
}

void face_on_wake() {
  if (!s_asleep && s_cur_init) return;
  s_asleep = false;
  face_react(FaceReaction::Wake);
}

void face_on_face_down() {
  s_asleep = true;
  s_react = FaceReaction::None;
}

void face_on_dim(bool dimmed) {
  s_dimmed = dimmed;
  if (dimmed && (night_now() || goodnight_active())) s_asleep = true;
  else if (!dimmed && s_asleep) face_on_wake();
}

void face_on_goodnight() {
  time_t now = time(nullptr);
  if (now > 1700000000) {
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_hour >= FACE_NIGHT_END) tm.tm_mday += 1;  // until the next morning
    tm.tm_hour = FACE_NIGHT_END, tm.tm_min = 0, tm.tm_sec = 0;
    s_goodnight_until = mktime(&tm);
  } else {
    s_goodnight_until = 0;
  }
  face_react(FaceReaction::Yawn);
  face_say("Good night!");
}

void face_on_snapshot(const HbSnapshot &snap) {
  int lights_on = 0;
  for (int i = 0; i < snap.entity_count; i++)
    if (snap.entities[i].kind == EntityKind::Light && snap.entities[i].on) lights_on++;
  bool air_bad = snap.pm25 > FACE_PM25_BAD;
  bool door = snap.door_known && snap.door_open;
  if (s_have_snapshot) {
    char buf[48];
    if (door && !s_prev_door) {
      face_react(FaceReaction::Surprise);
      s_lookup_until = lv_tick_get() + 4000;
      face_say("Oh! The door opened");
    } else if (air_bad && !s_air_bad) {
      face_react(FaceReaction::Worry);
      snprintf(buf, sizeof buf, "Air is poor \xC2\xB7 PM2.5 %d", snap.pm25);
      face_say(buf);
    } else if (lights_on > s_prev_lights_on) {
      face_react(FaceReaction::Cheer);
      face_say("Lights on!");
    } else if (!air_bad && s_air_bad) {
      face_say("Air is clean again");
    }
  }
  s_have_snapshot = true;
  s_prev_door = door;
  s_prev_lights_on = lights_on;
  s_air_bad = air_bad;
}

void face_on_status(const char *text, bool online) {
  // "Connecting..." at boot isn't worth worrying about.
  bool offline = !online && strncmp(text, "Connecting", 10) != 0;
  if (offline && !s_offline) face_say(text);
  if (!offline && s_offline) {
    face_react(FaceReaction::Cheer);
    face_say("Back online");
  }
  s_offline = offline;
}

// Keep the bubble to two short lines of printable ASCII (the font has nothing else
// besides a few symbols, and the round screen has no room for more).
static void bubble_text(const char *in, char *out, size_t n) {
  size_t o = 0;
  bool space = false;
  for (const unsigned char *p = (const unsigned char *)in; *p && o + 4 < n; p++) {
    if (*p == '\n' || *p == '\t' || *p == ' ') {
      space = o > 0;
      continue;
    }
    if (*p >= 0x80) {
      // Keep the three non-ASCII glyphs the font has (degree, middle dot, ellipsis); drop the rest.
      if ((p[0] == 0xC2 && (p[1] == 0xB0 || p[1] == 0xB7)) || (p[0] == 0xE2 && p[1] == 0x80 && p[2] == 0xA6)) {
        int len = p[0] == 0xC2 ? 2 : 3;
        if (space) out[o++] = ' ', space = false;
        memcpy(out + o, p, len);
        o += len;
        p += len - 1;
      } else {
        while ((p[1] & 0xC0) == 0x80) p++;
      }
      continue;
    }
    if (*p == '*' || *p == '#' || *p == '`') continue;  // markdown from the LLM
    if (space) out[o++] = ' ', space = false;
    out[o++] = *p;
  }
  out[o] = 0;
  const size_t max_chars = 64;
  if (strlen(out) > max_chars) {
    size_t cut = max_chars;
    while (cut > 40 && out[cut] != ' ') cut--;
    strcpy(out + cut, "\xE2\x80\xA6");
  }
}

void face_say(const char *text) {
  if (!s_bubble) return;
  char buf[96];
  bubble_text(text, buf, sizeof buf);
  if (!buf[0]) return;
  // Wrap at 270 px: size the label to the wrapped text (LVGL 8 won't wrap a content-sized label).
  lv_point_t sz;
  lv_txt_get_size(&sz, buf, &hb_inter_16, 0, 0, 270, LV_TEXT_FLAG_NONE);
  lv_obj_set_width(s_bubble_lbl, sz.x + 1);
  lv_label_set_text(s_bubble_lbl, buf);
  lv_obj_clear_flag(s_bubble, LV_OBJ_FLAG_HIDDEN);
  lv_obj_fade_in(s_bubble, 200, 0);
  uint32_t now = lv_tick_get();
  uint32_t len = strlen(buf);
  s_bubble_until = now + LV_CLAMP(2600, 1800 + len * 70, 7000);
  s_talk_until = now + LV_CLAMP(500, len * 45, 2400);
  s_last_event = now;
}

void face_debug_mood(FaceMood m) {
  s_debug_mood = m;
  s_debug_mood_set = true;
  s_react = FaceReaction::None;
}
