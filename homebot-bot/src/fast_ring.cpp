// See fast_ring.h.
#include "fast_ring.h"
#include <math.h>

#ifdef HB_BENCH
volatile uint32_t fast_ring_ms;
#endif

namespace {

struct Ring {
  float cx, cy;       // geometric centre (screen coords, pixel edges)
  float ro, ri;       // outer / inner radius
  bool full;          // whole circle
  float v0x, v0y;     // start direction
  float v1x, v1y;     // end direction
  bool wide;          // span > 180 degrees: test the complement instead
};

// Allowed x range (inclusive, pixel columns) for the angle span on row dy, as up to two
// intervals. The span's edges are rays from the centre, so each one is a half-plane whose
// boundary crosses the row at one x: no per-pixel angle maths.
struct Iv {
  int32_t lo, hi;
};

// Half-plane a*dx >= b in dx, as an x interval (x = column, dx = x + 0.5 - cx).
inline Iv half(float a, float b, float cx, int32_t xmin, int32_t xmax) {
  if (a > 1e-6f) return {LV_MAX(xmin, (int32_t)ceilf(b / a + cx - 0.5f)), xmax};
  if (a < -1e-6f) return {xmin, LV_MIN(xmax, (int32_t)floorf(b / a + cx - 0.5f))};
  return b <= 0 ? Iv{xmin, xmax} : Iv{1, 0};
}

inline Iv meet(Iv a, Iv b) { return {LV_MAX(a.lo, b.lo), LV_MIN(a.hi, b.hi)}; }

// Wedge from direction u clockwise to direction w (<= 180 degrees):
// cross(u, p) >= 0  ->  -u.y*dx >= -u.x*dy ;  cross(p, w) >= 0  ->  w.y*dx >= w.x*dy
inline Iv wedge(float ux, float uy, float wx, float wy, float dy, float cx, int32_t xmin, int32_t xmax) {
  return meet(half(-uy, -ux * dy, cx, xmin, xmax), half(wy, wx * dy, cx, xmin, xmax));
}

int angle_ranges(const Ring &r, float dy, float cx, int32_t xmin, int32_t xmax, Iv out[2]) {
  if (r.full) {
    out[0] = {xmin, xmax};
    return 1;
  }
  if (!r.wide) {
    out[0] = wedge(r.v0x, r.v0y, r.v1x, r.v1y, dy, cx, xmin, xmax);
    return out[0].lo <= out[0].hi;
  }
  // Wide span: everything except the (narrow) wedge from v1 to v0.
  Iv ex = wedge(r.v1x, r.v1y, r.v0x, r.v0y, dy, cx, xmin, xmax);
  if (ex.lo > ex.hi) {
    out[0] = {xmin, xmax};
    return 1;
  }
  int n = 0;
  if (ex.lo - 1 >= xmin) out[n++] = {xmin, ex.lo - 1};
  if (ex.hi + 1 <= xmax) out[n++] = {ex.hi + 1, xmax};
  return n;
}

inline void put_aa(lv_color_t *row, int32_t x, const Ring &r, float dy2, lv_color_t color, lv_opa_t opa) {
  const float dx = x + 0.5f - r.cx;
  const float d = sqrtf(dx * dx + dy2);
  float c = fminf(r.ro - d + 0.5f, d - r.ri + 0.5f);
  if (c <= 0) return;
  lv_opa_t a = c >= 1 ? opa : (lv_opa_t)(c * opa);
  row[x] = a >= LV_OPA_MAX ? color : lv_color_mix(color, row[x], a);
}

// Paint [lo, hi] of one ring side: AA pixels outside [slo, shi], a straight fill inside it.
inline void run(lv_color_t *row, int32_t lo, int32_t hi, int32_t slo, int32_t shi, const Ring &r, float dy2,
                lv_color_t color, lv_opa_t opa) {
  if (lo > hi) return;
  int32_t a = LV_MAX(lo, slo), b = LV_MIN(hi, shi);
  if (a > b) {  // no solid part on this row
    for (int32_t x = lo; x <= hi; x++) put_aa(row, x, r, dy2, color, opa);
    return;
  }
  for (int32_t x = lo; x < a; x++) put_aa(row, x, r, dy2, color, opa);
  if (opa >= LV_OPA_MAX) {
    for (int32_t x = a; x <= b; x++) row[x] = color;
  } else {
    for (int32_t x = a; x <= b; x++) row[x] = lv_color_mix(color, row[x], opa);
  }
  for (int32_t x = b + 1; x <= hi; x++) put_aa(row, x, r, dy2, color, opa);
}

// Paint the ring into the current draw buffer, clipped to the draw clip area. Per row: the
// ring is at most two runs (left and right of the hole); each run is a straight fill with a
// couple of anti-aliased pixels at each end, intersected with the angle range.
void paint(lv_draw_ctx_t *ctx, const Ring &r, lv_color_t color, lv_opa_t opa) {
  const lv_area_t *buf_a = ctx->buf_area;
  lv_area_t clip;
  lv_area_t box = {(lv_coord_t)floorf(r.cx - r.ro - 1), (lv_coord_t)floorf(r.cy - r.ro - 1),
                   (lv_coord_t)ceilf(r.cx + r.ro + 1), (lv_coord_t)ceilf(r.cy + r.ro + 1)};
  if (!_lv_area_intersect(&clip, ctx->clip_area, &box)) return;
  lv_color_t *buf = (lv_color_t *)ctx->buf;
  const int32_t stride = lv_area_get_width(buf_a);
  const float ro_out2 = (r.ro + 0.5f) * (r.ro + 0.5f), ro_in2 = (r.ro - 0.5f) * (r.ro - 0.5f);
  const float ri_out2 = (r.ri + 0.5f) * (r.ri + 0.5f), ri_in2 = (r.ri - 0.5f) * (r.ri - 0.5f);
  const float c = r.cx - 0.5f;  // x = c + dx

  for (int32_t y = clip.y1; y <= clip.y2; y++) {
    const float dy = y + 0.5f - r.cy, dy2 = dy * dy;
    if (dy2 >= ro_out2) continue;
    const float xo_out = sqrtf(ro_out2 - dy2);                     // |dx| beyond: empty
    const float xo_in = dy2 < ro_in2 ? sqrtf(ro_in2 - dy2) : -1;    // |dx| up to: inside outer edge
    const float xi_out = dy2 < ri_out2 ? sqrtf(ri_out2 - dy2) : -1; // |dx| from: outside inner edge
    const float xi_in = dy2 < ri_in2 ? sqrtf(ri_in2 - dy2) : -1;    // |dx| below: in the hole
    lv_color_t *row = buf + (y - buf_a->y1) * stride - buf_a->x1;

    Iv ang[2];
    const int na = angle_ranges(r, dy, r.cx, clip.x1, clip.x2, ang);
    // Ring runs (columns) and their solid cores.
    Iv runs[2], solid[2];
    int nr;
    if (xi_in < 0) {  // no hole on this row: one run
      runs[0] = {(int32_t)floorf(c - xo_out) + 1, (int32_t)ceilf(c + xo_out) - 1};
      solid[0] = xo_in < 0 ? Iv{1, 0}
                           : (xi_out < 0 ? Iv{(int32_t)ceilf(c - xo_in), (int32_t)floorf(c + xo_in)} : Iv{1, 0});
      nr = 1;
    } else {
      runs[0] = {(int32_t)floorf(c - xo_out) + 1, (int32_t)ceilf(c - xi_in) - 1};
      runs[1] = {(int32_t)floorf(c + xi_in) + 1, (int32_t)ceilf(c + xo_out) - 1};
      solid[0] = {(int32_t)ceilf(c - xo_in), (int32_t)floorf(c - xi_out)};
      solid[1] = {(int32_t)ceilf(c + xi_out), (int32_t)floorf(c + xo_in)};
      if (xo_in < 0) solid[0] = solid[1] = Iv{1, 0};
      nr = 2;
    }
    for (int i = 0; i < nr; i++)
      for (int k = 0; k < na; k++) {
        Iv v = meet(runs[i], ang[k]);
        run(row, v.lo, v.hi, solid[i].lo, solid[i].hi, r, dy2, color, opa);
      }
  }
}

void make_ring(Ring &r, float cx, float cy, float radius, float width, int32_t a0, int32_t a1) {
  r.cx = cx, r.cy = cy, r.ro = radius, r.ri = LV_MAX(0.0f, radius - width);
  a0 %= 360, a1 %= 360;
  if (a0 < 0) a0 += 360;
  if (a1 < 0) a1 += 360;
  int32_t span = (a1 - a0 + 360) % 360;
  r.full = span == 0;
  r.wide = span > 180;
  const float k = 3.14159265f / 180;
  r.v0x = cosf(a0 * k), r.v0y = sinf(a0 * k);
  r.v1x = cosf(a1 * k), r.v1y = sinf(a1 * k);
}

// One arc layer like lv_draw_arc(ctx, dsc, center, radius, start, end) would draw it.
void draw_arc(lv_draw_ctx_t *ctx, const lv_point_t &c, int32_t radius, int32_t width, int32_t start, int32_t end,
              lv_color_t color, lv_opa_t opa, bool rounded) {
  if (start == end || width <= 0 || radius <= 0 || opa <= LV_OPA_MIN) return;
  if (width > radius) width = radius;
  Ring r;
  const bool full = start + 360 == end || start == end + 360;
  make_ring(r, c.x, c.y, radius, width, start, full ? start : end);
  if (full) r.full = true, r.wide = false;
  paint(ctx, r, color, opa);
  if (rounded && !r.full) {
    // Round caps: small discs at both ends.
    const float k = 3.14159265f / 180, mid = radius - width / 2.0f;
    const int32_t ends[2] = {start, end};
    for (int32_t a : ends) {
      Ring cap;
      make_ring(cap, c.x + mid * cosf(a * k), c.y + mid * sinf(a * k), width / 2.0f, width, 0, 0);
      cap.full = true, cap.wide = false;
      paint(ctx, cap, color, opa);
    }
  }
}

// Same centre / radius maths as lv_arc's own draw (lv_arc.c get_center + indicator padding).
void arc_draw_cb(lv_event_t *e) {
#ifdef HB_BENCH
  struct T { uint32_t t0 = lv_tick_get(); ~T() { fast_ring_ms += lv_tick_get() - t0; } } timer;
#endif
  lv_obj_t *obj = lv_event_get_target(e);
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_arc_t *arc = (lv_arc_t *)obj;

  const lv_coord_t lb = lv_obj_get_style_pad_left(obj, LV_PART_MAIN);
  const lv_coord_t rb = lv_obj_get_style_pad_right(obj, LV_PART_MAIN);
  const lv_coord_t tb = lv_obj_get_style_pad_top(obj, LV_PART_MAIN);
  const lv_coord_t bb = lv_obj_get_style_pad_bottom(obj, LV_PART_MAIN);
  lv_coord_t r = (LV_MIN(lv_obj_get_width(obj) - lb - rb, lv_obj_get_height(obj) - tb - bb)) / 2;
  lv_point_t c = {(lv_coord_t)(obj->coords.x1 + r + lb), (lv_coord_t)(obj->coords.y1 + r + tb)};

  const lv_opa_t opa = lv_obj_get_style_opa_recursive(obj, LV_PART_MAIN);
  if (opa <= LV_OPA_MIN) return;
  draw_arc(ctx, c, r, lv_obj_get_style_arc_width(obj, LV_PART_MAIN), arc->bg_angle_start + arc->rotation,
           arc->bg_angle_end + arc->rotation, lv_obj_get_style_arc_color(obj, LV_PART_MAIN), opa,
           lv_obj_get_style_arc_rounded(obj, LV_PART_MAIN));

  const lv_coord_t li = lv_obj_get_style_pad_left(obj, LV_PART_INDICATOR);
  const lv_coord_t ri = lv_obj_get_style_pad_right(obj, LV_PART_INDICATOR);
  const lv_coord_t ti = lv_obj_get_style_pad_top(obj, LV_PART_INDICATOR);
  const lv_coord_t bi = lv_obj_get_style_pad_bottom(obj, LV_PART_INDICATOR);
  const lv_coord_t indic_r = r - LV_MAX4(li, ri, ti, bi);
  draw_arc(ctx, c, indic_r, lv_obj_get_style_arc_width(obj, LV_PART_INDICATOR), arc->indic_angle_start + arc->rotation,
           arc->indic_angle_end + arc->rotation, lv_obj_get_style_arc_color(obj, LV_PART_INDICATOR), opa,
           lv_obj_get_style_arc_rounded(obj, LV_PART_INDICATOR));
}

}  // namespace

void fast_ring_draw(lv_draw_ctx_t *ctx, lv_point_t c, int32_t radius, int32_t width, int32_t start, int32_t end,
                    lv_color_t color, lv_opa_t opa, bool rounded) {
  draw_arc(ctx, c, radius, width, start, end, color, opa, rounded);
}

void fast_ring_disc(lv_draw_ctx_t *ctx, float cx, float cy, float r, lv_color_t color, lv_opa_t opa) {
  if (r <= 0 || opa <= LV_OPA_MIN) return;
  Ring d;
  make_ring(d, cx, cy, r, r, 0, 0);
  d.full = true, d.wide = false;
  paint(ctx, d, color, opa);
}

void fast_ring_attach(lv_obj_t *arc) {
  // LVGL skips arcs with zero opacity, so its own (slow) arc drawing is off; the knob still draws.
  lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
  lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_INDICATOR);
  // DRAW_MAIN_BEGIN runs before the arc's own DRAW_MAIN, so the knob stays on top of the ring.
  lv_obj_add_event_cb(arc, arc_draw_cb, LV_EVENT_DRAW_MAIN_BEGIN, nullptr);
}
