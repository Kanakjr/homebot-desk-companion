// Desktop preview of the HomeBot Bot UI: renders each page to a raw RGB file.
// Build + run with `make sim` from the homebot-bot folder; see tools/sim/render.py.
#include <lvgl.h>
#include <stdio.h>
#include <time.h>
#include <vector>
#include <math.h>
#include <utility>
#include "ui.h"
#include "chonk_popin.h"
#include "movie.h"
#include "watch_screens.h"
#include <string.h>
#include "face.h"
#include <execinfo.h>
#include <signal.h>
#include <unistd.h>
static void on_crash(int sig) {
  void *bt[40];
  int n = backtrace(bt, 40);
  backtrace_symbols_fd(bt, n, 2);
  _exit(128 + sig);
}

#define W 466
#define H 466
static std::vector<lv_color_t> fb(W * H);

// ---- stubs for the board + HomeBot client ----
extern "C" void board_set_brightness(uint8_t) {}
extern "C" bool board_touch_take_cancel(void) { return false; }
extern "C" bool board_boot_button(void) { return false; }
extern "C" bool board_lvgl_lock(int) { return true; }
extern "C" void board_lvgl_unlock(void) {}
void hb_set_power(const HbEntity &e, bool on) { ui_on_control_done(e.id, true); }
static int n_light_cmds, n_media_cmds;
void hb_set_light(const char *id, int) { n_light_cmds++; ui_on_control_done(id, true); }
void hb_set_fan_mode(const char *id, const char *) { ui_on_control_done(id, true); }
void hb_set_color(const char *id, int, uint32_t) { ui_on_control_done(id, true); }
void hb_media(const char *id, const char *, float) { n_media_cmds++; ui_on_control_done(id, true); }
extern "C" bool imu_init(void) { return false; }
extern "C" bool imu_read(float *, float *, float *) { return false; }
void hb_refresh() {}
void hb_load_actions() {}
void hb_run_action(const HbAction &) {}
void provision_request_setup() {}
void companion_focus_session(const char *) {}
void companion_tile_action(const char *, const char *) {}
void companion_seen(const char *) {}
void companion_cmd(const char *a, float v) { printf("[sim] cmd %s %.1f\n", a, v); }
void companion_ambience(const char *p) { printf("[sim] ambience %s\n", p); }
bool hb_chat(const char *) { return true; }
bool hb_wifi_connected() { return true; }

static void flush_cb(lv_disp_drv_t *drv, const lv_area_t *a, lv_color_t *px) {
  for (int y = a->y1; y <= a->y2; y++)
    for (int x = a->x1; x <= a->x2; x++) fb[y * W + x] = *px++;
  lv_disp_flush_ready(drv);
}

static void pump(int ms) {
  for (int t = 0; t < ms; t += 5) {
    lv_tick_inc(5);
    lv_timer_handler();
  }
}

static void dump_now(const char *name);
static void dump(const char *name) {
  pump(600);
  dump_now(name);
}
static void dump_now(const char *name) {
  lv_obj_invalidate(lv_scr_act());
  lv_refr_now(nullptr);
  char path[256];
  snprintf(path, sizeof path, "%s.rgb", name);
  FILE *f = fopen(path, "wb");
  for (auto &c : fb) {
    uint8_t rgb[3] = {(uint8_t)(c.ch.red << 3), (uint8_t)(c.ch.green << 2), (uint8_t)(c.ch.blue << 3)};
    fwrite(rgb, 1, 3, f);
  }
  fclose(f);
  printf("wrote %s\n", path);
}

static void add(HbSnapshot &s, const char *id, const char *name, EntityKind k, bool on, int b, int bmax, float p,
                const char *mode = "") {
  HbEntity &e = s.entities[s.entity_count++];
  strlcpy(e.id, id, sizeof e.id);
  strlcpy(e.name, name, sizeof e.name);
  e.kind = k;
  e.on = on;
  e.brightness = b;
  e.bmax = bmax;
  e.power = p;
  strlcpy(e.mode, mode, sizeof e.mode);
}

// ---- scripted touch: a real LVGL pointer indev, so ui.cpp's gesture hook runs as on the board ----
static struct { bool down; int x, y; } touch;
static void touch_read(lv_indev_drv_t *, lv_indev_data_t *d) {
  d->point.x = touch.x;
  d->point.y = touch.y;
  d->state = touch.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
static void press(int x, int y, int hold_ms = 40) {
  touch = {true, x, y};
  pump(hold_ms);
}
static void move_to(int x, int y, int steps = 8) {
  const int x0 = touch.x, y0 = touch.y;
  for (int i = 1; i <= steps; i++) {
    touch.x = x0 + (x - x0) * i / steps;
    touch.y = y0 + (y - y0) * i / steps;
    pump(20);
  }
}
static void release() {
  touch.down = false;
  pump(60);
}
static void tap_at(int x, int y) {
  press(x, y, 60);
  release();
}
static void swipe(int x0, int y0, int x1, int y1) {
  press(x0, y0, 30);
  move_to(x1, y1);
  release();
}
// Pixel colour at (x, y) as 0xRRGGBB (approx., from RGB565).
static uint32_t px(int x, int y) {
  lv_obj_invalidate(lv_scr_act());
  lv_refr_now(nullptr);
  lv_color_t c = fb[y * W + x];
  return (c.ch.red << 19) | (c.ch.green << 10) | (c.ch.blue << 3);
}

int main() {
  signal(SIGSEGV, on_crash);
  signal(SIGBUS, on_crash);
  setvbuf(stdout, nullptr, _IONBF, 0);
  lv_init();
  static lv_disp_draw_buf_t buf;
  static std::vector<lv_color_t> b1(W * 60);
  lv_disp_draw_buf_init(&buf, b1.data(), nullptr, W * 60);
  static lv_disp_drv_t drv;
  lv_disp_drv_init(&drv);
  drv.hor_res = W;
  drv.ver_res = H;
  drv.flush_cb = flush_cb;
  drv.draw_buf = &buf;
  lv_disp_drv_register(&drv);
  static lv_indev_drv_t indev;
  lv_indev_drv_init(&indev);
  indev.type = LV_INDEV_TYPE_POINTER;
  indev.read_cb = touch_read;
  indev.long_press_time = 450;
  lv_indev_drv_register(&indev);

  ui_init();
  pump(2600);  // boot wake-up stretch
  dump_now("h00_boot");

  // Snapshot shaped like Kanak's live HomeBot (2026-11-19).
  static HbSnapshot s;
  add(s, "light.bedside", "Bedside", EntityKind::Light, true, 72, 100, NAN);
  add(s, "light.table_lamp", "Table Lamp", EntityKind::Light, false, 255, 255, NAN);
  add(s, "switch.workstation", "Workstation", EntityKind::Switch, true, -1, 255, 3.6f);
  add(s, "switch.desk", "Desk", EntityKind::Switch, true, -1, 255, 43.9f);
  add(s, "switch.printer_chamber_light", "Printer Chamber Light", EntityKind::Switch, false, -1, 255, NAN);
  add(s, "fan.air_purifier", "Air Purifier", EntityKind::Fan, true, -1, 255, NAN, "auto");
  s.temperature = 27.3f;
  s.humidity = 80;
  s.pm25 = 12;
  auto addm = [&](const char *id, const char *name, const char *st, const char *title, const char *artist, float vol) {
    HbMedia &m = s.media[s.media_count++];
    strlcpy(m.id, id, sizeof m.id); strlcpy(m.name, name, sizeof m.name); strlcpy(m.state, st, sizeof m.state);
    strlcpy(m.title, title, sizeof m.title); strlcpy(m.artist, artist, sizeof m.artist); m.volume = vol;
  };
  addm("media_player.spotify", "Spotify", "playing", "Blinding Lights", "The Weeknd", 0.42f);
  addm("media_player.kanak_s_echo_dot", "Echo Dot", "idle", "", "", 0.5f);
  strlcpy(s.printer_status, "printing", sizeof s.printer_status);
  s.printer_progress = 42; s.printer_remaining = 72; s.nozzle_temp = 220; s.bed_temp = 60;
  s.net_clients = 16; s.net_down = 491; s.net_up = 197;
  s.door_known = true;
  ui_on_status("HomeBot", true);
  ui_on_snapshot(s);
  ui_on_sys({23, 59, 91, 0});
  HbAction acts[4] = {{"good_night", "Good Night", true},
                      {"air_quality_alert", "Air Quality Alert", false},
                      {"morning_routine", "Morning Routine", false},
                      {"energy_report", "Energy Report", false}};
  ui_on_actions(acts, 4);
  s.door_open = true;  // the door opens: Pumpkin is surprised and the top arc lights up
  ui_on_snapshot(s);
  pump(1200);
  dump_now("h01_home_collar");

  // Partial-refresh check on Home: frames drawn only through the dirty areas must match a
  // full redraw (cat sprite, pupils and the collar on top of it), or the panel shows trails.
  {
    const FaceReaction rs[] = {FaceReaction::Pet, FaceReaction::LookAround, FaceReaction::Surprise,
                               FaceReaction::Yawn};
    int bad = 0;
    for (auto r : rs) {
      face_react(r);
      for (int step = 0; step < 6; step++) {
        pump(173);
        lv_refr_now(nullptr);
        std::vector<lv_color_t> partial = fb;
        lv_obj_invalidate(lv_scr_act());
        lv_refr_now(nullptr);
        int diff = 0, x1 = W, y1 = H, x2 = -1, y2 = -1;
        for (size_t k = 0; k < fb.size(); k++)
          if (partial[k].full != fb[k].full) {
            diff++;
            int x = k % W, y = k / W;
            x1 = x < x1 ? x : x1, y1 = y < y1 ? y : y1, x2 = x > x2 ? x : x2, y2 = y > y2 ? y : y2;
          }
        if (diff)
          printf("partial-refresh mismatch: reaction %d step %d: %d px in (%d,%d)-(%d,%d)\n", (int)r, step, diff, x1, y1,
                 x2, y2), bad++;
      }
    }
    printf("partial-refresh check done (%d mismatches)\n", bad);
  }
  pump(3000);

  // Swipes from Home, and back.
  ui_bench_goto_now(UI_CONTROLS);  // Home controls stack, first card = first light
  pump(400);
  dump_now("o1_lights");
  printf("controls card: %d of %d\n", ui_controls_page() + 1, ui_controls_count());
  // Drag the dial from 72% down to ~25% (compass 210 + 0.25*300 = 285 deg).
  {
    auto at = [](float deg) { float a = deg * 0.0174533f; return std::pair<int, int>(233 + (int)(205 * sinf(a)), 233 - (int)(205 * cosf(a))); };
    auto p0 = at(210 + 0.72f * 300), p1 = at(285);
    press(p0.first, p0.second, 40);
    move_to(p1.first, p1.second, 10);
    pump(100);
    dump_now("o1_lights_drag");
    release();
    pump(300);
  }
  // A swipe that starts on the bulb button must not toggle the light.
  swipe(233, 291, 233, 150);
  pump(400);
  printf("after swipe up on the bulb: card %d (a swipe, not a bulb tap)\n", ui_controls_page() + 1);
  // Swiping back from the bezel (away from the knob) must not drag the dial: no command, just home.
  {
    ui_bench_goto_now(UI_CONTROLS);
    ui_controls_goto(0);
    pump(300);
    const int l0 = n_light_cmds;
    swipe(430, 240, 160, 240);  // from the right bezel
    pump(300);
    printf("bezel swipe on a light card: %s, %d light commands (want home, 0)\n",
           lv_obj_has_flag(ui_bench_tile(UI_CONTROLS), LV_OBJ_FLAG_HIDDEN) ? "home" : "controls", n_light_cmds - l0);
    ui_bench_goto_now(UI_HOME);
    swipe(330, 240, 140, 250);  // Music (knob at 42%, top left)
    pump(300);
    const int m0 = n_media_cmds;
    swipe(430, 240, 160, 240);  // from the right bezel
    pump(300);
    printf("bezel swipe on Music: %s, %d media commands (want home, 0)\n",
           lv_obj_has_flag(ui_bench_tile(UI_MUSIC), LV_OBJ_FLAG_HIDDEN) ? "home" : "music", n_media_cmds - m0);
    ui_bench_goto_now(UI_HOME);
    pump(200);
  }
  swipe(330, 240, 140, 250);  // left -> Music
  pump(400);
  dump_now("o2_music");
  swipe(140, 240, 330, 240);  // back
  pump(300);
  swipe(240, 330, 240, 140);  // up -> Mac rings
  pump(400);
  dump_now("o3_mac");
  tap_at(233, 233);           // centre: next metric
  pump(200);
  dump_now("o3_mac_ram");
  swipe(240, 140, 240, 330);  // back
  pump(300);
  swipe(240, 140, 240, 330);  // down -> Clock
  pump(400);
  dump_now("o4_clock");
  swipe(240, 330, 240, 140);
  pump(300);
  // (v1 collar-arc taps and the 12 s auto-return are gone: the UX suite in ux_run.py covers dwell.)

  // Mac running hot: red collar, worried Pumpkin looking down.
  for (int i = 0; i < 3; i++) ui_on_sys({96, 70, 91, 0});
  pump(1500);
  dump_now("h02_mac_hot");
  swipe(240, 330, 240, 140);
  pump(400);
  dump_now("o3_mac_hot");
  swipe(240, 140, 240, 330);
  ui_on_sys({20, 59, 91, 0});
  pump(3000);

  // Movie mode: playing, then paused, then an episode near its end.
  NowPlaying np = {"playing", "The Long Night Shift", "2026", "movie", 7680, 2950, 80};
  movie_on_now_playing(np);
  pump(600);
  dump_now("m0_movie_playing");
  strcpy(np.state, "paused");
  movie_on_now_playing(np);
  pump(3200);
  dump_now("m1_movie_paused");
  NowPlaying ep = {"playing", "Night Patrol", "S2 E5", "episode", 2700, 2620, 60};
  movie_on_now_playing(ep);
  pump(600);
  dump_now("m2_episode_end");
  // Seek: drag the ring from its knob.
  {
    float f = 2620.0f / 2700, a = f * 360 * 0.0174533f;
    press(233 + (int)(210 * sinf(a)), 233 - (int)(210 * cosf(a)), 60);
    float a2 = (f - 0.2f) * 360 * 0.0174533f;
    move_to(233 + (int)(210 * sinf(a2)), 233 - (int)(210 * cosf(a2)), 10);
    pump(100);
    dump_now("m3_movie_seek");
    release();
  }
  NowPlaying idle = {"idle"};
  movie_on_now_playing(idle);
  pump(800);
  dump_now("h03_home_after_movie");

  // UI v2 Stepped Chonk Cat pop-in over Mac rings
  ui_bench_goto_now(UI_MAC);
  PopinEvent ev{};
  strlcpy(ev.kind, "agent_waiting", sizeof ev.kind);
  strlcpy(ev.text, "cinema wants to run Bash", sizeof ev.text);
  strlcpy(ev.mood, "surprised", sizeof ev.mood);
  strlcpy(ev.target, "crew", sizeof ev.target);
  ui_on_event(ev);
  pump(400);
  dump_now("p0_chonk_popin");

  // UI v2 Pixel-Block screens preview
  chonk_popin_dismiss();

  // Voice assistant states (over whatever screen is open)
  for (const char *st : {"listening", "thinking", "speaking"}) {
    ui_on_voice(st);
    pump(400);
    char name[32];
    snprintf(name, sizeof name, "v_%s", st);
    dump_now(name);
  }
  ui_on_voice("idle");
  pump(100);
  AgentsState ag{};
  ag.count = 3;
  ag.five_pct = 42, ag.five_reset_min = 95, ag.week_pct = 18, ag.week_reset_min = 5000;
  ag.sessions[0].run_s = 340, ag.sessions[1].run_s = 95;
  ag.today = {6, 134, 23, 9, "000000000124310242100000"};
  strlcpy(ag.sessions[0].id, "s1", sizeof ag.sessions[0].id);
  strlcpy(ag.sessions[0].repo, "homebot-bot", sizeof ag.sessions[0].repo);
  strlcpy(ag.sessions[0].provider, "claude", sizeof ag.sessions[0].provider);
  strlcpy(ag.sessions[0].step, "Needs input", sizeof ag.sessions[0].step);
  ag.sessions[0].state = AGENT_WAITING;
  strlcpy(ag.sessions[1].id, "gem-1", sizeof ag.sessions[1].id);
  strlcpy(ag.sessions[1].repo, "esp-ui-v2", sizeof ag.sessions[1].repo);
  strlcpy(ag.sessions[1].provider, "gemini", sizeof ag.sessions[1].provider);
  strlcpy(ag.sessions[1].step, "Flashing build", sizeof ag.sessions[1].step);
  ag.sessions[1].state = AGENT_WORKING;
  strlcpy(ag.sessions[2].id, "s2", sizeof ag.sessions[2].id);
  strlcpy(ag.sessions[2].repo, "homeserver", sizeof ag.sessions[2].repo);
  strlcpy(ag.sessions[2].provider, "claude", sizeof ag.sessions[2].provider);
  strlcpy(ag.sessions[2].step, "16 tests OK", sizeof ag.sessions[2].step);
  ag.sessions[2].state = AGENT_DONE;
  strlcpy(ag.sessions[2].result, "Fixed the login bug and added a test for it. All 42 tests pass.", sizeof ag.sessions[2].result);
  ag.sessions[2].run_s = 252, ag.sessions[2].ago_s = 180, ag.sessions[2].edits = 3;
  ui_on_agents(ag);
  ui_on_sys({28, 62, 49, 0, 28});

  ui_bench_goto_now(UI_CONTROLS);
  ui_controls_goto(ui_controls_count() - 2);
  pump(200);
  dump_now("p1_plugs");
  ui_controls_goto(ui_controls_count() - 1);
  pump(200);
  dump_now("p1_air");
  ui_bench_goto_now(UI_CREW);
  pump(200);
  dump_now("p2_crew");
  AgentsState none{};
  none.five_pct = none.week_pct = none.today.runs = none.today.commits = -1;
  ui_on_agents(none);
  ui_bench_goto_now(UI_MAC);
  tap_at(233, 233);
  pump(450);
  dump_now("p4_stats_crosshair");
  ui_bench_goto_now(UI_MUSIC);
  pump(200);
  dump_now("p5_music_pixel");

  // Watch OS 2.1 screens: Pixel Pet, Media+EQ, Tile Carousel (Room, Pulse, Git, Macros, + Add Tile)
  ui_bench_goto_now(UI_CONTROLS);
  ui_controls_goto(0);
  pump(500);
  dump_now("w_controls");

  ui_bench_goto_now(UI_MUSIC);
  pump(600);
  dump_now("w_media_eq");

  ui_on_tiles_meta(4);
  TileData tp{};
  tp.idx = 1; tp.total = 4; tp.tpl = TPL_SPARKLINE_KV; tp.accent = 0x34d399; tp.pct = 38;
  strlcpy(tp.id, "pulse", sizeof tp.id);
  strlcpy(tp.title, "PULSE \xC2\xB7 MAC MINI", sizeof tp.title);
  strlcpy(tp.spark, "2233454323456432", sizeof tp.spark);
  tp.row_count = 3;
  strlcpy(tp.rows[0].key, "Top CPU", sizeof tp.rows[0].key); strlcpy(tp.rows[0].val, "clang 38%", sizeof tp.rows[0].val); tp.rows[0].col = 0x34d399;
  strlcpy(tp.rows[1].key, "Top RAM", sizeof tp.rows[1].key); strlcpy(tp.rows[1].val, "node 4.2G", sizeof tp.rows[1].val); tp.rows[1].col = 0x60a5fa;
  strlcpy(tp.rows[2].key, "Net I/O", sizeof tp.rows[2].key); strlcpy(tp.rows[2].val, "12.4 MB/s", sizeof tp.rows[2].val); tp.rows[2].col = 0xf59e0b;
  ui_on_tile(tp);

  TileData tg{};
  tg.idx = 2; tg.total = 4; tg.tpl = TPL_MATRIX_GRID; tg.accent = 0x39d353; tg.pct = 76;
  strlcpy(tg.id, "git", sizeof tg.id);
  strlcpy(tg.title, "GIT STREAK \xC2\xB7 KANAKJR", sizeof tg.title);
  strlcpy(tg.metric, "18 DAYS", sizeof tg.metric);
  strlcpy(tg.sub, "412 commits this yr", sizeof tg.sub);
  strlcpy(tg.grid, "01231024312342101234342120341243210234421342310234", sizeof tg.grid);
  ui_on_tile(tg);

  ui_bench_goto_now(UI_TILES);
  watch_tiles_goto(0);
  pump(200);
  dump_now("w_tile_room");
  watch_tiles_goto(1);
  pump(200);
  dump_now("w_tile_pulse");
  watch_tiles_goto(2);
  pump(200);
  dump_now("w_tile_git");
  watch_tiles_goto(3);
  pump(200);
  dump_now("w_tile_macros");
  watch_tiles_goto(4);
  pump(200);
  dump_now("w_tile_store");
  return 0;
}
