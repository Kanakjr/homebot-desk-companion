#include "voice_face.h"
#include <lvgl.h>
#include <math.h>
#include <string.h>
#include "chonk_cat_stencils.h"
#include "fast_ring.h"

extern const lv_font_t hb_inter_32;

namespace {

constexpr uint32_t QUIET_MS = 30000;  // the Mac repeats the state every 10 s: silence means it is gone

// "Halo": black screen, a stepped glow behind a white cat, and a ring of pixel blocks round the
// rim that moves differently in each state. Only the parts of the ring that changed are redrawn.
enum class Motion : uint8_t { Bounce, Orbit, Pulse };  // hearing you, working, talking

struct Look {
  const char *state, *caption;
  Motion motion;
  uint32_t outer, inner, block, tip;  // glow discs, then ring blocks and the outermost row
  uint16_t ms;
  uint8_t count;
  ChonkFrameId frames[5];
};

constexpr uint32_t CAT = 0xffffff, SPARK = 0xffe066;
constexpr uint32_t STEP_MS = 90;  // ring animation step

const Look LOOKS[] = {
  {"listening", "Listening", Motion::Bounce, 0x2a0508, 0x5c0b14, 0xe8323f, 0xff9aa0, 420, 5,
   {CHONK_IDLE_0, CHONK_IDLE_0, CHONK_IDLE_0, CHONK_BLINK, CHONK_IDLE_0}},
  {"thinking", "Working on it", Motion::Orbit, 0x12062b, 0x2a1062, 0x8b5cf6, 0xd8c7ff, 270, 5,
   {CHONK_WORKING_0, CHONK_WORKING_1, CHONK_WORKING_0, CHONK_WORKING_1, CHONK_BLINK}},
  {"speaking", "Speaking", Motion::Pulse, 0x02190d, 0x064023, 0x22c55e, 0xa7f3c4, 180, 5,
   {CHONK_IDLE_0, CHONK_IDLE_0, CHONK_IDLE_0, CHONK_BLINK, CHONK_IDLE_0}},
};

constexpr uint8_t PX = 19;  // cat cell size, 12 x 10 cells
constexpr int16_t CAT_CY = 200, GLOW_CY = 219, MID = 233;
constexpr int SPOKES = 56, GROUPS = 14, PER_GROUP = SPOKES / GROUPS;  // 14 redraw areas: under LVGL's limit of 32
constexpr int RING_R = 222, ROW = 13, BLOCK = 10, MAX_ROWS = 4;

lv_area_t s_group_area[GROUPS];
lv_point_t s_pos[SPOKES][MAX_ROWS];  // centre of every block, worked out once
uint8_t s_len[SPOKES], s_shade[SPOKES];

lv_obj_t *s_wrap, *s_cat, *s_label;
lv_timer_t *s_anim, *s_ring, *s_quiet;
const Look *s_look;
uint8_t s_step;
uint32_t s_since;  // when this state began

// The voice variation of the cat: a slot below the eyes opens sideways, two cells then four.
const uint8_t MOUTH[] = {1, 2, 1, 0, 2, 1, 2, 0};

void cat_draw(lv_event_t *e) {
  if (!s_look) return;
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_area_t a;
  lv_obj_get_coords(lv_event_get_target(e), &a);
  const int16_t cx = (a.x1 + a.x2) / 2;
  const int16_t cy = (a.y1 + a.y2) / 2;
  chonk_draw_centered(ctx, s_look->frames[s_step % s_look->count], cx, cy, PX,
                      lv_color_hex(CAT), lv_color_hex(SPARK), false);
  if (strcmp(s_look->state, "speaking")) return;
  const uint8_t open = MOUTH[s_step % sizeof MOUTH];
  if (!open) return;
  lv_draw_rect_dsc_t gap;
  lv_draw_rect_dsc_init(&gap);
  gap.bg_color = lv_color_hex(s_look->inner);
  const int16_t x0 = cx - 6 * PX, y0 = cy - 5 * PX;
  const lv_area_t slot = {(lv_coord_t)(x0 + (open == 1 ? 3 : 2) * PX), (lv_coord_t)(y0 + 6 * PX),
                          (lv_coord_t)(x0 + (open == 1 ? 5 : 6) * PX - 1), (lv_coord_t)(y0 + 7 * PX - 1)};
  lv_draw_rect(ctx, &gap, &slot);
}

// How long each spoke is (1..4 blocks) and how bright, at this moment of this state.
void spoke(int i, uint32_t t, uint8_t &len, uint8_t &shade) {
  shade = 255;
  if (s_look->motion == Motion::Bounce) {          // a level meter all the way round
    len = 1 + (uint8_t)(2.6f * fabsf(sinf(t / 230.0f + (i * 37 % 56) * 0.11f)) + 0.5f);
  } else if (s_look->motion == Motion::Orbit) {    // one comet going round
    float d = fmodf(t / 1400.0f - (float)i / SPOKES + 10.0f, 1.0f);
    len = d < 0.12f ? 3 : 1;
    shade = (uint8_t)(255 * (d > 0.4f ? 0.16f : 1.0f - d * 2.1f));
  } else {                                         // waves from the top, down both sides
    const int from_top = i < SPOKES - i ? i : SPOKES - i;
    const float w = sinf(t / 130.0f - from_top / 3.0f);
    len = 1 + (uint8_t)(w > 0 ? 3.0f * w + 0.5f : 0);
  }
}

void ring_step() {
  const uint32_t t = lv_tick_elaps(s_since);
  for (int g = 0; g < GROUPS; g++) {
    bool changed = false;
    for (int i = g * PER_GROUP; i < (g + 1) * PER_GROUP; i++) {
      uint8_t len, shade;
      spoke(i, t, len, shade);
      changed |= len != s_len[i] || shade != s_shade[i];
      s_len[i] = len;
      s_shade[i] = shade;
    }
    if (changed) lv_obj_invalidate_area(s_wrap, &s_group_area[g]);
  }
}

void ring_cb(lv_timer_t *) { ring_step(); }

void wrap_draw(lv_event_t *e) {
  if (!s_look) return;
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  const lv_area_t &clip = *ctx->clip_area;
  // The glow discs: skip the disc's work when the area being redrawn lies wholly inside it.
  const int xs[] = {clip.x1, clip.x2}, ys[] = {clip.y1, clip.y2};
  auto inside = [&](int r) {
    for (const int x : xs)
      for (const int y : ys)
        if ((x - MID) * (x - MID) + (y - GLOW_CY) * (y - GLOW_CY) > (r - 2) * (r - 2)) return false;
    return true;
  };
  lv_draw_rect_dsc_t rect;
  lv_draw_rect_dsc_init(&rect);
  if (inside(172)) {
    rect.bg_color = lv_color_hex(s_look->inner);
    lv_draw_rect(ctx, &rect, &clip);
  } else if (inside(228)) {
    rect.bg_color = lv_color_hex(s_look->outer);
    lv_draw_rect(ctx, &rect, &clip);
    fast_ring_disc(ctx, MID, GLOW_CY, 172, lv_color_hex(s_look->inner), LV_OPA_COVER);
  } else {
    fast_ring_disc(ctx, MID, GLOW_CY, 228, lv_color_hex(s_look->outer), LV_OPA_COVER);
    fast_ring_disc(ctx, MID, GLOW_CY, 172, lv_color_hex(s_look->inner), LV_OPA_COVER);
  }
  for (int i = 0; i < SPOKES; i++) {
    for (int k = 0; k < s_len[i]; k++) {
      const lv_point_t p = s_pos[i][k];
      const lv_area_t a = {(lv_coord_t)(p.x - BLOCK / 2), (lv_coord_t)(p.y - BLOCK / 2),
                           (lv_coord_t)(p.x + BLOCK / 2 - 1), (lv_coord_t)(p.y + BLOCK / 2 - 1)};
      if (a.x1 > clip.x2 || a.x2 < clip.x1 || a.y1 > clip.y2 || a.y2 < clip.y1) continue;
      rect.bg_color = lv_color_mix(lv_color_hex(k ? s_look->block : s_look->tip), lv_color_hex(s_look->outer), s_shade[i]);
      lv_draw_rect(ctx, &rect, &a);
    }
  }
}

void layout() {
  for (int g = 0; g < GROUPS; g++) s_group_area[g] = {10000, 10000, -10000, -10000};
  for (int i = 0; i < SPOKES; i++) {
    const float a = i * 6.2831853f / SPOKES - 1.5707963f;
    lv_area_t &box = s_group_area[i / PER_GROUP];
    for (int k = 0; k < MAX_ROWS; k++) {
      const lv_point_t p = {(lv_coord_t)(MID + cosf(a) * (RING_R - k * ROW)), (lv_coord_t)(MID + sinf(a) * (RING_R - k * ROW))};
      s_pos[i][k] = p;
      box.x1 = LV_MIN(box.x1, p.x - BLOCK / 2), box.y1 = LV_MIN(box.y1, p.y - BLOCK / 2);
      box.x2 = LV_MAX(box.x2, p.x + BLOCK / 2), box.y2 = LV_MAX(box.y2, p.y + BLOCK / 2);
    }
  }
}

void anim_cb(lv_timer_t *) {
  s_step++;
  lv_obj_invalidate(s_cat);
}

void hide() {
  lv_obj_add_flag(s_wrap, LV_OBJ_FLAG_HIDDEN);
  lv_timer_pause(s_anim);
  lv_timer_pause(s_ring);
  lv_timer_pause(s_quiet);
  s_look = nullptr;
}

void quiet_cb(lv_timer_t *) { hide(); }
void tap_cb(lv_event_t *) { hide(); }  // tap to get the screen back; the next state shows it again

void build() {
  s_wrap = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_wrap);
  lv_obj_set_size(s_wrap, lv_disp_get_hor_res(nullptr), lv_disp_get_ver_res(nullptr));
  lv_obj_set_style_bg_color(s_wrap, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(s_wrap, LV_OPA_COVER, 0);
  lv_obj_add_flag(s_wrap, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(s_wrap, tap_cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(s_wrap, wrap_draw, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_clear_flag(s_wrap, LV_OBJ_FLAG_SCROLLABLE);
  layout();

  s_cat = lv_obj_create(s_wrap);
  lv_obj_remove_style_all(s_cat);
  lv_obj_set_size(s_cat, 12 * PX + 4, 10 * PX + 4);
  lv_obj_align(s_cat, LV_ALIGN_TOP_MID, 0, CAT_CY - (10 * PX + 4) / 2);
  lv_obj_clear_flag(s_cat, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_cat, cat_draw, LV_EVENT_DRAW_MAIN, nullptr);

  s_label = lv_label_create(s_wrap);
  lv_obj_set_style_text_font(s_label, &hb_inter_32, 0);
  lv_obj_set_style_text_color(s_label, lv_color_white(), 0);
  lv_obj_align(s_label, LV_ALIGN_TOP_MID, 0, 334);

  s_ring = lv_timer_create(ring_cb, STEP_MS, nullptr);
  s_anim = lv_timer_create(anim_cb, 420, nullptr);
  s_quiet = lv_timer_create(quiet_cb, QUIET_MS, nullptr);
}

}  // namespace

void voice_face_show(const char *state) {
  if (!strcmp(state, "wake")) state = "listening";  // red from the moment the wake word lands
  const Look *look = nullptr;
  for (const Look &l : LOOKS)
    if (!strcmp(l.state, state)) look = &l;
  if (!look) {
    if (s_wrap) hide();
    return;
  }
  if (!s_wrap) build();
  lv_timer_reset(s_quiet);
  lv_timer_resume(s_quiet);
  if (look == s_look) return;  // the keep-alive: leave the animation running
  s_look = look;
  s_step = 0;
  s_since = lv_tick_get();
  lv_label_set_text(s_label, look->caption);
  lv_obj_align(s_label, LV_ALIGN_TOP_MID, 0, 334);
  lv_obj_clear_flag(s_wrap, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_wrap);
  ring_step();
  lv_obj_invalidate(s_wrap);
  lv_timer_set_period(s_anim, look->ms);
  lv_timer_resume(s_anim);
  lv_timer_resume(s_ring);
}

bool voice_face_visible() { return s_wrap && !lv_obj_has_flag(s_wrap, LV_OBJ_FLAG_HIDDEN); }
