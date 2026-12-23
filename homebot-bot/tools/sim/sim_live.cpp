// Live emulator of the HomeBot Bot round UI: the real LVGL + src/ui.cpp (and the real companion
// protocol parser) running in real time on the desktop. Driven over stdin by tools/sim/live.py,
// which serves it to a browser and lets scripts tap, swipe, inject hub messages and take shots.
//
// stdin, one command per line (replies are single stdout lines with a tag):
//   down X Y | move X Y | up          raw finger, through the board's press/release filter
//   tap X Y [hold_ms]                 scripted tap (runs in virtual time)
//   swipe X0 Y0 X1 Y1 [ms]            scripted swipe (virtual time)
//   ff MS                             fast-forward virtual time (timers, auto-return, anims)
//   inject {json}                     one companion hub line -> companion_handle_line()
//   scenario NAME                     load HomeBot REST mock data (home | empty | hot | demo)
//   demo_tick MS                      demo mode's Mac stats + agents at time MS (the firmware's no-setup data)
//   setup_screen show|hide            the setup overlay with sample network details
//   goto N | tile N (on Home controls: card N)                   jump to a UiScreen / a tile index (no animation)
//   state                             -> STATE {...}
//   targets                           -> TARGETS [...] clickable objects with an event callback
//   tapmap SCREEN STEP [TILE] [HOLD]  -> TAPMAP {...} what a tap (held HOLD ms) does at each grid point
//   quit
// stdout tags: FX (a command the UI sent to HomeBot / the hub), STATE, TARGETS, TAPMAP, READY;
// anything else is the firmware's own log.
//
// The frame buffer is shared through a memory-mapped file (argv[1]): 16-byte header
// {magic 'HBFB', frame counter, W, H} then W*H RGB888.
#include <lvgl.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>
#include <execinfo.h>
#include <string>
#include <vector>
#include "chonk_popin.h"
#include "companion_proto.h"
#include "face.h"
#include "flick.h"
#include "movie.h"
#include "demo.h"
#include "setup_screen.h"
#include "ui.h"
#include "watch_screens.h"

#define W 466
#define H 466
#define PRESS_FILTER_MS 40    // lcd_bsp.c: a press needs 4 consecutive reads at 100 Hz
#define RELEASE_FILTER_MS 20  // a release needs 2

static uint8_t *g_fb;  // mmap: header + RGB888
static volatile uint32_t *g_frame;
static std::vector<std::string> g_fx;
static long g_px_flushed, g_flushes;

static void on_crash(int sig) {
  void *bt[40];
  int n = backtrace(bt, 40);
  backtrace_symbols_fd(bt, n, 2);
  _exit(128 + sig);
}

static void fx(const char *fmt, ...) {
  char b[256];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  g_fx.push_back(b);
  printf("FX %s\n", b);
}

// ---- stubs for the board, the HomeBot REST client and the hub link: every outbound call is an FX ----
static int g_bright = -1;
extern "C" void board_set_brightness(uint8_t v) {
  g_bright = v;
  static int last = -1;
  if (v != last) printf("BRIGHT %d\n", v), last = v;
}
extern "C" bool board_touch_take_cancel(void) { return false; }
static bool g_boot_down;  // "button" command
extern "C" bool board_boot_button(void) { return g_boot_down; }
extern "C" bool board_lvgl_lock(int) { return true; }
extern "C" void board_lvgl_unlock(void) {}
extern "C" bool imu_init(void) { return false; }
extern "C" bool imu_read(float *, float *, float *) { return false; }
void hb_set_power(const HbEntity &e, bool on) { fx("{\"to\":\"homebot\",\"a\":\"power\",\"id\":\"%s\",\"on\":%s}", e.id, on ? "true" : "false"); ui_on_control_done(e.id, true); }
void hb_set_light(const char *id, int b) { fx("{\"to\":\"homebot\",\"a\":\"light\",\"id\":\"%s\",\"brightness\":%d}", id, b); ui_on_control_done(id, true); }
void hb_set_color(const char *id, int k, uint32_t rgb) {
  if (k > 0) fx("{\"to\":\"homebot\",\"a\":\"color\",\"id\":\"%s\",\"kelvin\":%d}", id, k);
  else fx("{\"to\":\"homebot\",\"a\":\"color\",\"id\":\"%s\",\"rgb\":\"#%06x\"}", id, (unsigned)rgb);
  ui_on_control_done(id, true);
}
void hb_set_fan_mode(const char *id, const char *m) { fx("{\"to\":\"homebot\",\"a\":\"fan_mode\",\"id\":\"%s\",\"mode\":\"%s\"}", id, m); ui_on_control_done(id, true); }
void hb_media(const char *id, const char *a, float v) { fx("{\"to\":\"homebot\",\"a\":\"media\",\"id\":\"%s\",\"cmd\":\"%s\",\"v\":%.2f}", id, a, isnan(v) ? -1.f : v); ui_on_control_done(id, true); }
void hb_refresh() {}
void hb_load_actions() {}
void hb_run_action(const HbAction &a) { fx("{\"to\":\"homebot\",\"a\":\"run\",\"id\":\"%s\",\"scene\":%s}", a.id, a.is_scene ? "true" : "false"); ui_on_action_done(a.id, true); }
bool hb_chat(const char *m) { fx("{\"to\":\"homebot\",\"a\":\"chat\",\"text\":\"%s\"}", m); return true; }
bool hb_wifi_connected() { return true; }
// Hub messages use the exact JSON companion.cpp would send, so live.py can forward them.
void companion_cmd(const char *a, float v) {
  if (isnan(v)) fx("{\"to\":\"hub\",\"t\":\"cmd\",\"a\":\"%s\"}", a);
  else fx("{\"to\":\"hub\",\"t\":\"cmd\",\"a\":\"%s\",\"v\":%.1f}", a, v);
}
void companion_ambience(const char *p) { fx("{\"to\":\"hub\",\"t\":\"amb\",\"preset\":\"%s\"}", p); }
static bool g_setup_requested;
void provision_request_setup() { g_setup_requested = true; }
void companion_focus_session(const char *id) { fx("{\"to\":\"hub\",\"t\":\"focus_session\",\"id\":\"%s\"}", id); }
void companion_tile_action(const char *t, const char *a) { fx("{\"to\":\"hub\",\"t\":\"tile_action\",\"tile\":\"%s\",\"a\":\"%s\"}", t, a); }
void companion_lock(const char *f) { fx("{\"to\":\"hub\",\"t\":\"lock\",\"face\":\"%s\"}", f ? f : ""); }
void companion_seen(const char *k) { fx("{\"to\":\"hub\",\"t\":\"seen\",\"kind\":\"%s\"}", k); }

// ---- display ----
static void flush_cb(lv_disp_drv_t *drv, const lv_area_t *a, lv_color_t *px) {
  uint8_t *base = g_fb + 16;
  for (int y = a->y1; y <= a->y2; y++)
    for (int x = a->x1; x <= a->x2; x++, px++) {
      uint8_t *o = base + (y * W + x) * 3;
      o[0] = px->ch.red << 3 | px->ch.red >> 2;
      o[1] = px->ch.green << 2 | px->ch.green >> 4;
      o[2] = px->ch.blue << 3 | px->ch.blue >> 2;
    }
  g_px_flushed += (long)(a->x2 - a->x1 + 1) * (a->y2 - a->y1 + 1);
  g_flushes++;
  if (lv_disp_flush_is_last(drv)) (*g_frame)++;
  lv_disp_flush_ready(drv);
}

// ---- touch: raw finger -> the board's debounce filter -> LVGL (ui.cpp's touch_hook wraps this) ----
static struct {
  bool raw;
  int x, y;
  uint32_t raw_since;  // tick when raw changed
  bool out;            // filtered state LVGL sees
} T;
static void set_raw(bool down, int x, int y) {
  if (down != T.raw) T.raw_since = lv_tick_get();
  T.raw = down;
  if (down) T.x = x, T.y = y;
}
static void touch_read(lv_indev_drv_t *, lv_indev_data_t *d) {
  const uint32_t held = lv_tick_elaps(T.raw_since);
  if (T.raw && !T.out && held >= PRESS_FILTER_MS) T.out = true;
  if (!T.raw && T.out && held >= RELEASE_FILTER_MS) T.out = false;
  d->point.x = T.x;
  d->point.y = T.y;
  d->state = T.out ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void pump(int ms) {
  for (int t = 0; t < ms; t += 5) {
    lv_tick_inc(5);
    lv_timer_handler();
  }
}
static void s_tap(int x, int y, int hold = 70) {
  set_raw(true, x, y);
  pump(hold);
  set_raw(false, x, y);
  pump(80);
}
static void s_swipe(int x0, int y0, int x1, int y1, int ms = 180) {
  set_raw(true, x0, y0);
  pump(50);
  const int steps = ms / 15 > 2 ? ms / 15 : 2;
  for (int i = 1; i <= steps; i++) {
    set_raw(true, x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps);
    pump(15);
  }
  set_raw(false, x1, y1);
  pump(80);
}

// ---- HomeBot REST mock data (there is no wire path for it in the sim yet) ----
static void add(HbSnapshot &s, const char *id, const char *name, EntityKind k, bool on, int b, int bmax, float p,
                const char *mode = "") {
  HbEntity &e = s.entities[s.entity_count++];
  strlcpy(e.id, id, sizeof e.id);
  strlcpy(e.name, name, sizeof e.name);
  e.kind = k, e.on = on, e.brightness = b, e.bmax = bmax, e.power = p;
  strlcpy(e.mode, mode, sizeof e.mode);
}
static void scenario(const char *name) {
  static HbSnapshot s;
  s = HbSnapshot();
  if (!strcmp(name, "demo")) {  // exactly what a fresh web-flasher board shows
    demo_snapshot(s);
    int n;
    const HbAction *acts = demo_actions(&n);
    ui_on_actions(acts, n);
    ui_on_status("Demo", true);
    ui_on_snapshot(s);
    printf("LOG scenario demo loaded\n");
    return;
  }
  if (strcmp(name, "empty")) {
    add(s, "light.bedside", "Bedside", EntityKind::Light, true, 72, 100, NAN);
    s.entities[s.entity_count - 1].caps = HB_CAP_TEMP, s.entities[s.entity_count - 1].kelvin = 2500;  // Tapo L530
    add(s, "light.table_lamp", "Table Lamp", EntityKind::Light, false, 255, 255, NAN);
    s.entities[s.entity_count - 1].caps = HB_CAP_TEMP | HB_CAP_RGB;  // WiZ RGBW
    s.entities[s.entity_count - 1].kelvin = -1;
    add(s, "switch.workstation", "Workstation", EntityKind::Switch, true, -1, 255, 3.6f);
    add(s, "switch.desk", "Desk", EntityKind::Switch, true, -1, 255, 43.9f);
    add(s, "switch.lamp_plug", "Lamp Plug", EntityKind::Switch, false, -1, 255, NAN);
    add(s, "fan.air_purifier", "Air Purifier", EntityKind::Fan, true, -1, 255, NAN, "auto");
    s.temperature = 27.3f, s.humidity = 62, s.pm25 = 12;
    HbMedia &m = s.media[s.media_count++];
    strlcpy(m.id, "media_player.spotify", sizeof m.id);
    strlcpy(m.name, "Spotify", sizeof m.name);
    strlcpy(m.state, "playing", sizeof m.state);
    strlcpy(m.title, "Blinding Lights", sizeof m.title);
    strlcpy(m.artist, "The Weeknd", sizeof m.artist);
    m.volume = 0.42f;
    HbMedia &m2 = s.media[s.media_count++];  // a second player, so the source pill has something to switch to
    strlcpy(m2.id, "media_player.living_room", sizeof m2.id);
    strlcpy(m2.name, "Living Room Speaker", sizeof m2.name);
    strlcpy(m2.state, "paused", sizeof m2.state);
    m2.volume = 0.30f;
    strlcpy(s.printer_status, "printing", sizeof s.printer_status);
    s.printer_progress = 42, s.printer_remaining = 72, s.nozzle_temp = 220, s.bed_temp = 60;
    s.net_clients = 16, s.net_down = 491, s.net_up = 197;
    s.door_known = true;
    static HbAction acts[4] = {{"good_night", "Good Night", true},
                               {"air_quality_alert", "Air Quality Alert", false},
                               {"morning_routine", "Morning Routine", false},
                               {"energy_report", "Energy Report", false}};
    ui_on_actions(acts, 4);
  }
  ui_on_status("HomeBot", true);
  ui_on_snapshot(s);
  if (!strcmp(name, "hot"))
    for (int i = 0; i < 3; i++) ui_on_sys({96, 88, 91, 2, 40});
  printf("LOG scenario %s loaded\n", name);
}

// ---- introspection ----
struct EvDsc {  // mirrors lv_event.c's private _lv_event_dsc_t (LVGL 8.4)
  lv_event_cb_t cb;
  void *user_data;
  lv_event_code_t filter : 8;
};
static bool visible(lv_obj_t *o) {
  for (; o; o = lv_obj_get_parent(o))
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return false;
  return true;
}
static bool has_tap_cb(lv_obj_t *o) {
  if (!o->spec_attr) return false;
  EvDsc *d = (EvDsc *)o->spec_attr->event_dsc;
  for (int i = 0; i < o->spec_attr->event_dsc_cnt; i++) {
    int f = d[i].filter & ~LV_EVENT_PREPROCESS;
    if (f == LV_EVENT_CLICKED || f == LV_EVENT_SHORT_CLICKED || f == LV_EVENT_PRESSED || f == LV_EVENT_ALL ||
        f == LV_EVENT_LONG_PRESSED || f == LV_EVENT_RELEASED)
      return true;
  }
  return false;
}
static void walk(lv_obj_t *o, std::string &out, int depth) {
  if (!visible(o)) return;
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) && has_tap_cb(o)) {
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    const int pad = o->spec_attr ? o->spec_attr->ext_click_pad : 0;  // what the finger actually hits
    a.x1 -= pad, a.y1 -= pad, a.x2 += pad, a.y2 += pad;
    char b[200];
    const char *txt = "";
    // first label child gives the target a readable name
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++) {
      lv_obj_t *c = lv_obj_get_child(o, i);
      if (lv_obj_check_type(c, &lv_label_class)) {
        txt = lv_label_get_text(c);
        break;
      }
    }
    std::string t;
    for (const char *p = txt; *p && t.size() < 24; p++)
      if (*p >= 0x20 && *p < 0x7f && *p != '"' && *p != '\\') t += *p;
    snprintf(b, sizeof b, "%s{\"x1\":%d,\"y1\":%d,\"x2\":%d,\"y2\":%d,\"label\":\"%s\",\"depth\":%d}",
             out.size() > 1 ? "," : "", a.x1, a.y1, a.x2, a.y2, t.c_str(), depth);
    out += b;
  }
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++) walk(lv_obj_get_child(o, i), out, depth + 1);
}
static void print_targets() {
  lv_obj_update_layout(lv_scr_act());
  lv_obj_update_layout(lv_layer_top());
  std::string out = "[";
  walk(lv_scr_act(), out, 0);
  walk(lv_layer_top(), out, 0);
  out += "]";
  printf("TARGETS %s\n", out.c_str());
}
static void print_state() {
  static uint32_t last_t;
  static long last_px, last_fl;
  const uint32_t now = lv_tick_get(), dt = now - last_t ? now - last_t : 1;
  printf("STATE {\"screen\":%d,\"tile\":%d,\"tiles\":%d,\"movie\":%s,\"popin\":%s,\"tick\":%u,"
         "\"card\":%d,\"cards\":%d,\"idle_ms\":%u,\"frame\":%u,\"px_per_s\":%ld,\"flushes_per_s\":%ld,\"touch\":%s,"
         "\"crew_view\":%d,\"setup_screen\":%s,\"setup_requested\":%s,\"bright\":%d}\n",
         ui_current_screen(), watch_tiles_current(), watch_tiles_count(), movie_active() ? "true" : "false",
         chonk_popin_visible() ? "true" : "false", now, ui_controls_page(), ui_controls_count(), lv_disp_get_inactive_time(nullptr), *g_frame,
         (g_px_flushed - last_px) * 1000 / dt, (g_flushes - last_fl) * 1000 / dt, T.out ? "true" : "false",
         ui_crew_view(), setup_screen_visible() ? "true" : "false", g_setup_requested ? "true" : "false", g_bright);
  last_t = now, last_px = g_px_flushed, last_fl = g_flushes;
}

// What a tap does at every grid point of one screen: the screen it ends on + every FX it sent.
static void tapmap(int screen, int step, int tile, int hold) {
  auto reset = [&] {
    if (chonk_popin_visible()) chonk_popin_dismiss();
    if (ui_current_screen() == screen) ui_bench_goto_now(screen == UI_CREW ? UI_MUSIC : UI_CREW);
    ui_bench_goto_now(screen);
    if (screen == UI_TILES && tile >= 0) watch_tiles_goto(tile);
    if (screen == UI_CONTROLS && tile >= 0) ui_controls_goto(tile);
    pump(30);
  };
  printf("TAPMAP {\"begin\":true,\"screen\":%d,\"tile\":%d,\"step\":%d}\n", screen, tile, step);
  for (int y = step / 2; y < H; y += step)
    for (int x = step / 2; x < W; x += step) {
      if ((x - 233) * (x - 233) + (y - 233) * (y - 233) > 230 * 230) continue;
      reset();
      g_fx.clear();
      s_tap(x, y, hold);
      pump(200);
      std::string sig = "screen=" + std::to_string(ui_current_screen());
      if (ui_current_screen() == UI_TILES) sig += ",tile=" + std::to_string(watch_tiles_current());
      if (chonk_popin_visible()) sig += ",popin";
      for (auto &f : g_fx) {
        sig += ";";
        for (char c : f) sig += (c == '"' || c == '\\') ? '\'' : c;
      }
      printf("TAPMAP {\"x\":%d,\"y\":%d,\"sig\":\"%s\"}\n", x, y, sig.c_str());
    }
  reset();
  printf("TAPMAP {\"end\":true}\n");
}

static uint32_t mono_ms() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static void command(char *line) {
  char cmd[16] = "";
  int a = 0, b = 0, c = 0, d = 0, e = 0;
  int n = sscanf(line, "%15s %d %d %d %d %d", cmd, &a, &b, &c, &d, &e);
  if (n < 1) return;
  if (!strcmp(cmd, "down") || !strcmp(cmd, "move")) set_raw(true, a, b);
  else if (!strcmp(cmd, "up")) set_raw(false, T.x, T.y);
  else if (!strcmp(cmd, "tap")) s_tap(a, b, n >= 4 ? c : 70);
  else if (!strcmp(cmd, "swipe")) s_swipe(a, b, c, d, n >= 6 ? e : 180);
  else if (!strcmp(cmd, "ff")) pump(a);
  else if (!strcmp(cmd, "inject")) companion_handle_line(line + 7);
  else if (!strcmp(cmd, "scenario")) {
    char nm[24] = "home";
    sscanf(line, "%*s %23s", nm);
    scenario(nm);
  } else if (!strcmp(cmd, "goto")) ui_bench_goto_now(a);
  else if (!strcmp(cmd, "tile")) ui_current_screen() == UI_CONTROLS ? ui_controls_goto(a) : watch_tiles_goto(a);
  else if (!strcmp(cmd, "state")) print_state();
  else if (!strcmp(cmd, "targets")) print_targets();
  else if (!strcmp(cmd, "tapmap")) tapmap(a, n >= 3 && b > 0 ? b : 12, n >= 4 ? c : -1, n >= 5 && d > 0 ? d : 70);
  else if (!strcmp(cmd, "button")) {  // button short|long|down|up: the BOOT key
    char how[8] = "short";
    sscanf(line, "%*s %7s", how);
    if (!strcmp(how, "down")) g_boot_down = true;
    else if (!strcmp(how, "up")) g_boot_down = false;
    else {
      g_boot_down = true;
      pump(!strcmp(how, "long") ? 900 : 150);
      g_boot_down = false;
      pump(120);
    }
  } else if (!strcmp(cmd, "demo_tick")) {
    AgentsState ag;
    PopinEvent ev;
    const bool pop = demo_agents((uint32_t)a, ag, &ev);
    ui_on_sys(demo_sys((uint32_t)a));
    ui_on_agents(ag);
    if (pop) ui_on_event(ev);
    pump(60);
  } else if (!strcmp(cmd, "setup_screen")) {
    char how[8] = "show";
    sscanf(line, "%*s %7s", how);
    if (!strcmp(how, "hide")) setup_screen_hide();
    else setup_screen_show("HomeBot-Setup-1A2B", "48213907", "http://192.168.4.1");
    pump(60);
  } else if (!strcmp(cmd, "night")) {  // night on|off|auto
    char w[8] = "";
    sscanf(line, "%*s %7s", w);
    ui_set_night_override(!strcmp(w, "on") ? 1 : !strcmp(w, "off") ? 0 : -1);
    pump(60);
  } else if (!strcmp(cmd, "shake")) {  // shake left|right|up|down: a confirmed double flick
    char dir[8] = "";
    sscanf(line, "%*s %7s", dir);
    const int f = !strcmp(dir, "left") ? FLICK_LEFT : !strcmp(dir, "right") ? FLICK_RIGHT
                : !strcmp(dir, "up") ? FLICK_UP : !strcmp(dir, "down") ? FLICK_DOWN : FLICK_NONE;
    if (f != FLICK_NONE) ui_flick(f);
    pump(60);
  }
  else if (!strcmp(cmd, "dump")) {  // every visible label with its screen box (debugging)
    struct D { static void walk(lv_obj_t *o, int depth, bool vis) {
      vis = vis && !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN);
      if (!vis) return;
      if (lv_obj_check_type(o, &lv_label_class))
        printf("DUMP %d %d,%d-%d,%d %s\n", depth, o->coords.x1, o->coords.y1, o->coords.x2, o->coords.y2, lv_label_get_text(o));
      for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++) walk(lv_obj_get_child(o, i), depth + 1, vis);
    } };
    D::walk(lv_scr_act(), 0, true);
    D::walk(lv_layer_top(), 0, true);
    fflush(stdout);
  }
  else if (!strcmp(cmd, "redraw")) {  // force a full-screen redraw (stale-draw check)
    lv_obj_invalidate(lv_scr_act());
    lv_obj_invalidate(lv_layer_top());
    pump(40);
  }
  else if (!strcmp(cmd, "quit")) exit(0);
  else printf("LOG unknown command: %s\n", cmd);
}

int main(int argc, char **argv) {
  signal(SIGSEGV, on_crash);
  signal(SIGBUS, on_crash);
  setvbuf(stdout, nullptr, _IOLBF, 0);
  const char *fb_path = argc > 1 ? argv[1] : "/tmp/homebot-live.fb";
  const size_t fb_size = 16 + W * H * 3;
  int fd = open(fb_path, O_RDWR | O_CREAT | O_TRUNC, 0644);
  if (fd < 0 || ftruncate(fd, fb_size)) return perror("fb"), 1;
  g_fb = (uint8_t *)mmap(nullptr, fb_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  memcpy(g_fb, "HBFB", 4);
  g_frame = (volatile uint32_t *)(g_fb + 4);
  ((uint32_t *)g_fb)[2] = W, ((uint32_t *)g_fb)[3] = H;

  lv_init();
  static lv_disp_draw_buf_t buf;
  static std::vector<lv_color_t> b1(W * 60);  // same 60-line partial buffer as the board
  lv_disp_draw_buf_init(&buf, b1.data(), nullptr, W * 60);
  static lv_disp_drv_t drv;
  lv_disp_drv_init(&drv);
  drv.hor_res = W, drv.ver_res = H, drv.flush_cb = flush_cb, drv.draw_buf = &buf;
  lv_disp_drv_register(&drv);
  static lv_indev_drv_t indev;
  lv_indev_drv_init(&indev);
  indev.type = LV_INDEV_TYPE_POINTER;
  indev.read_cb = touch_read;
  indev.long_press_time = 450;
  lv_indev_drv_register(&indev);

  ui_init();
  if (argc > 2) scenario(argv[2]);
  printf("READY %s\n", fb_path);

  static char in[4096];
  size_t len = 0;
  uint32_t last = mono_ms();
  for (;;) {
    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(0, &rf);
    struct timeval tv = {0, 5000};
    if (select(1, &rf, nullptr, nullptr, &tv) > 0) {
      ssize_t r = read(0, in + len, sizeof in - 1 - len);
      if (r <= 0) return 0;  // bridge went away
      len += r;
      char *start = in, *nl;
      while ((nl = (char *)memchr(start, '\n', in + len - start))) {
        *nl = 0;
        command(start);
        start = nl + 1;
      }
      len = in + len - start;
      memmove(in, start, len);
      if (len >= sizeof in - 1) len = 0;
    }
    const uint32_t now = mono_ms();
    if (now != last) lv_tick_inc(now - last), last = now;
    lv_timer_handler();
  }
}
