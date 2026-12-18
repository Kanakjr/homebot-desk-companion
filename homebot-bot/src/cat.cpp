// Movie-night cat (Pumpkin). See cat.h.
#include "cat.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include "cat_pack.h"

#ifdef ARDUINO
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#define CAT_LOG(...) Serial.printf(__VA_ARGS__)
static uint32_t now_us() { return (uint32_t)esp_timer_get_time(); }
static void *alloc_big(size_t n) {
  void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p : malloc(n);
}
#else
#include <time.h>
#define CAT_LOG(...) printf(__VA_ARGS__)
static uint32_t now_us() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint32_t)(ts.tv_sec * 1000000ull + ts.tv_nsec / 1000);
}
static void *alloc_big(size_t n) { return malloc(n); }
#endif

#define PUPIL_COL 0x1A1410
#define SHINE_COL 0xFFFFFF
#define FRAME_MS (1000 / CAT_FPS)

static const CatPack *s_pack = &CAT_PACK_FACE;
static lv_obj_t *s_obj;
static lv_timer_t *s_timer;
static uint8_t *s_idx;             // pack w x h palette indices (PSRAM, sized for the biggest pack)
static lv_color_t s_pal[256];
static int s_clip = -1, s_frame;   // playing
static int s_base;                 // looping clip to return to
static bool s_visible;
static float s_gx, s_gy;
static lv_area_t s_pupil[2];       // last drawn pupil areas (with highlight), object-local
static bool s_pupil_valid;
static uint8_t s_dim = 255;       // brightness of the sprite (scene wheel dims Pumpkin)

// perf log
static uint32_t s_dec_us, s_dec_max, s_dec_n, s_log_t0;

static int clip_index(const char *name) {
  for (int i = 0; i < s_pack->nclips; i++)
    if (!strcmp(s_pack->clips[i].name, name)) return i;
  return -1;
}

static const CatFrame &cur() { return s_pack->frames[s_pack->clips[s_clip].first + s_frame]; }

static void invalidate_local(int x1, int y1, int x2, int y2) {
  if (!s_obj || x2 < x1 || y2 < y1) return;
  lv_area_t a = {(lv_coord_t)(s_obj->coords.x1 + x1), (lv_coord_t)(s_obj->coords.y1 + y1),
                 (lv_coord_t)(s_obj->coords.x1 + x2), (lv_coord_t)(s_obj->coords.y1 + y2)};
  lv_obj_invalidate_area(s_obj, &a);
}

// Decode the current frame into the index buffer and invalidate only the pixels it changed
// (key frames cover the whole window, but going back to idle usually changes very little).
static void decode() {
  const uint32_t t0 = now_us();
  const CatFrame &f = cur();
  const int W = s_pack->w;
  const uint8_t *p = s_pack->data + f.data;
  const int x1 = f.rect[0], y1 = f.rect[1], x2 = f.rect[2], y2 = f.rect[3];
  int cx1 = W, cy1 = W, cx2 = -1, cy2 = -1;
  for (int y = y1; y <= y2; y++) {
    uint8_t *row = s_idx + y * W;
    int x = x1;
    while (x <= x2) {
      const int n = p[0], v = p[1];
      p += 2;
      if (v != CAT_KEEP) {
        uint8_t *d = row + x;
        int a = 0;
        while (a < n && d[a] == v) a++;
        if (a < n) {
          int b = n - 1;
          while (d[b] == v) b--;
          memset(d + a, v, b - a + 1);
          if (x + a < cx1) cx1 = x + a;
          if (x + b > cx2) cx2 = x + b;
          if (y < cy1) cy1 = y;
          cy2 = y;
        }
      }
      x += n;
    }
  }
  const uint32_t dt = now_us() - t0;
  s_dec_us += dt;
  if (dt > s_dec_max) s_dec_max = dt;
  s_dec_n++;
  invalidate_local(cx1, cy1, cx2, cy2);
}

static void start_clip(int c) {
  if (c < 0) return;
  s_clip = c;
  s_frame = 0;
  decode();  // frame 0 is a key frame
}

// Pupil geometry for eye i, object-local; false when the eye is shut.
struct Pupil { float cx, cy, rx, ry, s; };
static bool pupil(int i, Pupil &o) {
  const CatEye &e = cur().eye[i];
  if (e.open < 90) return false;  // ~0.35 open
  o.s = e.prx / 13.0f;            // art scale (13 = pupil rx at 466 px)
  o.rx = e.prx;
  o.ry = e.pry < e.ry * 0.86f ? e.pry : e.ry * 0.86f;
  const float mx = e.rx - o.rx - 6 * o.s, my = e.ry - o.ry - 3 * o.s;
  o.cx = e.x + s_gx * mx;
  o.cy = e.y + s_gy * (my > 0 ? my : 0);
  return true;
}

static void pupil_areas(lv_area_t out[2]) {
  for (int i = 0; i < 2; i++) {
    Pupil p;
    if (!pupil(i, p)) {
      out[i] = {0, 0, -1, -1};
      continue;
    }
    // Pupil plus its highlight (which can poke out of a squashed pupil mid-blink).
    const float hr = 6 * p.s, hx = p.cx - 5 * p.s, hy = p.cy - p.ry * 0.5f;
    out[i] = {(lv_coord_t)floorf(fminf(p.cx - p.rx, hx - hr) - 1), (lv_coord_t)floorf(fminf(p.cy - p.ry, hy - hr) - 1),
              (lv_coord_t)ceilf(fmaxf(p.cx + p.rx, hx + hr) + 1), (lv_coord_t)ceilf(fmaxf(p.cy + p.ry, hy + hr) + 1)};
  }
}

static void refresh_pupils() {
  lv_area_t a[2];
  pupil_areas(a);
  // Compare the exact geometry, not just the rounded box: a sub-pixel move redraws differently
  // (anti-aliasing) and must be invalidated too, or the panel keeps the old pupil.
  static Pupil last[2];
  static bool last_open[2];
  for (int i = 0; i < 2; i++) {
    Pupil p = {};
    const bool open = pupil(i, p);
    const bool same_geom = open == last_open[i] && (!open || !memcmp(&p, &last[i], sizeof p));
    last[i] = p, last_open[i] = open;
    if (s_pupil_valid && same_geom && !memcmp(&a[i], &s_pupil[i], sizeof a[i])) continue;
    if (s_pupil_valid) invalidate_local(s_pupil[i].x1, s_pupil[i].y1, s_pupil[i].x2, s_pupil[i].y2);
    invalidate_local(a[i].x1, a[i].y1, a[i].x2, a[i].y2);
    s_pupil[i] = a[i];
  }
  s_pupil_valid = true;
}

static void tick_cb(lv_timer_t *) {
  const CatClip &c = s_pack->clips[s_clip];
  if (s_frame + 1 < c.count) {
    s_frame++;
    decode();
  } else if (c.loop) {
    if (c.count > 1) start_clip(s_clip);  // a one-frame loop (idle) has nothing to redo
  } else {
    start_clip(s_base);
  }
  refresh_pupils();

  const uint32_t now = lv_tick_get();
  if (now - s_log_t0 >= 5000) {
    if (s_dec_n)
      CAT_LOG("[cat] %lu frames decoded, avg %lu us, max %lu us\n", (unsigned long)s_dec_n,
              (unsigned long)(s_dec_us / s_dec_n), (unsigned long)s_dec_max);
    s_dec_us = s_dec_max = s_dec_n = 0;
    s_log_t0 = now;
  }
}

// Anti-aliased (horizontally) filled ellipse into the draw buffer, screen coords, clipped.
static void fill_ellipse(lv_color_t *buf, const lv_area_t *ba, const lv_area_t &clip, float cx, float cy,
                         float rx, float ry, lv_color_t col, uint8_t opa) {
  const int bw = lv_area_get_width(ba);
  int y1 = (int)floorf(cy - ry), y2 = (int)ceilf(cy + ry);
  if (y1 < clip.y1) y1 = clip.y1;
  if (y2 > clip.y2) y2 = clip.y2;
  for (int y = y1; y <= y2; y++) {
    const float dy = (y + 0.5f - cy) / ry;
    if (dy <= -1 || dy >= 1) continue;
    const float hw = rx * sqrtf(1 - dy * dy);
    const float l = cx - hw, r = cx + hw;
    int xa = (int)floorf(l), xb = (int)floorf(r);
    if (xa < clip.x1) xa = clip.x1;
    if (xb > clip.x2) xb = clip.x2;
    lv_color_t *row = buf + (y - ba->y1) * bw - ba->x1;
    for (int x = xa; x <= xb; x++) {
      float cov = 1;  // how much of this pixel the span covers
      if (x < l) cov -= l - x;
      if (x + 1 > r) cov -= x + 1 - r;
      if (cov <= 0) continue;
      const uint8_t a = (uint8_t)(cov * opa);
      row[x] = a >= 250 ? col : lv_color_mix(col, row[x], a);
    }
  }
}

static void draw_cb(lv_event_t *ev) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(ev);
  const int ox = s_obj->coords.x1, oy = s_obj->coords.y1, W = s_pack->w;
  lv_area_t clip;
  if (!_lv_area_intersect(&clip, ctx->clip_area, &s_obj->coords)) return;
  // Sprite: palette lookup straight into the draw buffer (this object is opaque).
  const lv_area_t *ba = ctx->buf_area;
  const int bw = lv_area_get_width(ba);
  lv_color_t *buf = (lv_color_t *)ctx->buf;
  const int w = lv_area_get_width(&clip);
  for (int y = clip.y1; y <= clip.y2; y++) {
    const uint8_t *src = s_idx + (y - oy) * W + (clip.x1 - ox);
    lv_color_t *dst = buf + (y - ba->y1) * bw + (clip.x1 - ba->x1);
    for (int i = 0; i < w; i++) dst[i] = s_pal[src[i]];
  }
  // Pupils: tall dark ovals with a white highlight, following the gaze.
  for (int i = 0; i < 2; i++) {
    Pupil p;
    if (!pupil(i, p)) continue;
    const float cx = p.cx + ox, cy = p.cy + oy;
    fill_ellipse(buf, ba, clip, cx, cy, p.rx, p.ry, lv_color_hex(PUPIL_COL), 255);
    const float hr = 6 * p.s;
    fill_ellipse(buf, ba, clip, cx - 5 * p.s, cy - p.ry * 0.5f, hr, hr, lv_color_hex(SHINE_COL), (uint8_t)(235 * s_dim / 255));
  }
}


static void build_palette() {
  for (int i = 0; i < 256; i++) {
    const uint16_t c = s_pack->palette[i];
    const uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    s_pal[i] = lv_color_make((((r << 3) | (r >> 2)) * s_dim / 255), (((g << 2) | (g >> 4)) * s_dim / 255),
                             (((b << 3) | (b >> 2)) * s_dim / 255));
  }
}

static void load_pack(const CatPack *pk) {
  s_pack = pk;
  build_palette();
  memset(s_idx, 0, CAT_MAX_W * CAT_MAX_H);
}

void cat_set_dim(uint8_t level) {
  if (level == s_dim) return;
  s_dim = level;
  build_palette();
  if (s_obj) lv_obj_invalidate(s_obj);
}

lv_obj_t *cat_build(lv_obj_t *parent, int dx, int dy) {
  s_idx = (uint8_t *)alloc_big(CAT_MAX_W * CAT_MAX_H);
  load_pack(&CAT_PACK_FACE);
  s_obj = lv_obj_create(parent);
  lv_obj_remove_style_all(s_obj);
  lv_obj_set_size(s_obj, s_pack->w, s_pack->h);
  lv_obj_align(s_obj, LV_ALIGN_CENTER, dx, dy);
  lv_obj_clear_flag(s_obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_obj, draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
  s_base = clip_index("idle");
  start_clip(s_base);
  s_timer = lv_timer_create(tick_cb, FRAME_MS, nullptr);
  s_visible = true;
  s_log_t0 = lv_tick_get();
  return s_obj;
}

void cat_attach(lv_obj_t *parent, int dx, int dy, bool small) {
  if (!s_obj) return;
  const CatPack *pk = small ? &CAT_PACK_MOVIE : &CAT_PACK_FACE;
  if (pk != s_pack) {
    // Both packs have the same clip names: keep the base and restart what was playing.
    const char *base = s_pack->clips[s_base].name, *playing = s_pack->clips[s_clip].name;
    load_pack(pk);
    lv_obj_set_size(s_obj, pk->w, pk->h);
    s_base = clip_index(base);
    if (s_base < 0) s_base = clip_index("idle");
    const int c = clip_index(playing);
    start_clip(c >= 0 ? c : s_base);
  }
  if (lv_obj_get_parent(s_obj) != parent) lv_obj_set_parent(s_obj, parent);
  lv_obj_align(s_obj, LV_ALIGN_CENTER, dx, dy);
  lv_obj_move_background(s_obj);
  s_pupil_valid = false;
  lv_obj_invalidate(s_obj);
}

void cat_set_visible(bool visible) {
  if (!s_timer || visible == s_visible) return;
  s_visible = visible;
  if (visible) {
    lv_timer_resume(s_timer);
    lv_obj_invalidate(s_obj);
  } else {
    lv_timer_pause(s_timer);
  }
}

static bool s_forced;

static void set_base(int c) {
  if (c < 0 || c == s_base) return;
  const bool on_base = s_clip == s_base;
  s_base = c;
  if (on_base) start_clip(c);
}

void cat_force_base(const char *clip) {
  s_forced = false;
  if (clip) {
    set_base(clip_index(clip));
    s_forced = true;
  }
}

lv_obj_t *cat_obj() { return s_obj; }

void cat_set_base(const char *clip) {
  if (s_forced) return;
  set_base(clip_index(clip));
}

void cat_play(const char *clip) {
  if (!s_obj) return;
  if (!strcmp(clip, "ear")) clip = (rand() & 1) ? "earL" : "earR";
  const int c = clip_index(clip);
  if (c < 0) return;
  const bool busy = s_clip != s_base;
  if (busy && !strcmp(clip, "blink")) return;
  if (busy && c == s_clip) return;  // already playing it
  // Asleep: no blinking shut eyes open.
  if (!strcmp(s_pack->clips[s_base].name, "sleep") && !strcmp(clip, "blink")) return;
  start_clip(c);
}

void cat_set_gaze(float gx, float gy) {
  s_gx = gx < -1 ? -1 : gx > 1 ? 1 : gx;
  s_gy = gy < -1 ? -1 : gy > 1 ? 1 : gy;
  if (s_visible && s_obj) refresh_pupils();
}
