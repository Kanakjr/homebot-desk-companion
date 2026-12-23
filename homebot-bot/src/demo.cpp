// Demo mode sample data. See demo.h.
#include "demo.h"
#include <string.h>
#include <math.h>
#include <stdio.h>

static HbSnapshot s_demo;
static bool s_ready;

static void cpy(char *d, size_t n, const char *s) {
  strncpy(d, s ? s : "", n - 1);
  d[n - 1] = 0;
}

static HbEntity &add(const char *id, const char *name, EntityKind k, bool on, int b, int bmax, float p,
                     const char *mode = "") {
  HbEntity &e = s_demo.entities[s_demo.entity_count++];
  memset(&e, 0, sizeof e);
  cpy(e.id, sizeof e.id, id);
  cpy(e.name, sizeof e.name, name);
  e.kind = k, e.on = on, e.brightness = b, e.bmax = bmax, e.power = p, e.kelvin = -1;
  cpy(e.mode, sizeof e.mode, mode);
  return e;
}

static void seed() {
  s_demo = HbSnapshot();
  HbEntity &bed = add("light.bedside", "Bedside", EntityKind::Light, true, 72, 100, NAN);
  bed.caps = HB_CAP_TEMP, bed.kelvin = 2700;
  HbEntity &lamp = add("light.table_lamp", "Table Lamp", EntityKind::Light, false, 200, 255, NAN);
  lamp.caps = HB_CAP_TEMP | HB_CAP_RGB;
  add("light.desk_strip", "Desk Strip", EntityKind::Light, true, 40, 100, NAN).caps = HB_CAP_RGB;
  add("switch.monitor", "Monitor", EntityKind::Switch, true, -1, 255, 28.4f);
  add("switch.lamp_plug", "Lamp Plug", EntityKind::Switch, false, -1, 255, NAN);
  add("fan.air_purifier", "Air Purifier", EntityKind::Fan, true, -1, 255, NAN, "auto");
  s_demo.temperature = 23.5f, s_demo.humidity = 48, s_demo.pm25 = 9;
  HbMedia &m = s_demo.media[s_demo.media_count++];
  cpy(m.id, sizeof m.id, "media_player.demo");
  cpy(m.name, sizeof m.name, "Spotify");
  cpy(m.state, sizeof m.state, "playing");
  cpy(m.title, sizeof m.title, "Midnight City");
  cpy(m.artist, sizeof m.artist, "M83");
  m.volume = 0.4f;
  s_demo.net_clients = 9, s_demo.net_down = 320, s_demo.net_up = 85;
  s_ready = true;
}

static HbEntity *find(const char *id) {
  if (!s_ready) seed();
  for (int i = 0; i < s_demo.entity_count; i++)
    if (!strcmp(s_demo.entities[i].id, id)) return &s_demo.entities[i];
  return nullptr;
}

void demo_snapshot(HbSnapshot &out) {
  if (!s_ready) seed();
  out = s_demo;
}

const HbAction *demo_actions(int *count) {
  static const HbAction A[] = {{"good_night", "Good Night", true}, {"focus", "Focus Lights", true},
                               {"morning", "Morning Routine", false}};
  *count = 3;
  return A;
}

bool demo_power(const char *id, bool on) {
  HbEntity *e = find(id);
  if (!e) return false;
  e->on = on;
  if (e->kind == EntityKind::Switch && !isnan(e->power)) e->power = on ? 28.4f : 0.3f;
  return true;
}

bool demo_light(const char *id, int b) {
  HbEntity *e = find(id);
  if (!e) return false;
  e->on = b > 0;
  if (b > 0) e->brightness = b;
  return true;
}

bool demo_color(const char *id, int kelvin, uint32_t) {
  HbEntity *e = find(id);
  if (!e) return false;
  e->on = true;
  e->kelvin = kelvin > 0 ? kelvin : -1;
  return true;
}

bool demo_fan(const char *id, const char *mode) {
  HbEntity *e = find(id);
  if (!e) return false;
  cpy(e->mode, sizeof e->mode, mode);
  e->on = true;
  return true;
}

bool demo_media(const char *id, const char *action, float volume) {
  if (!s_ready) seed();
  static const char *const SONGS[][2] = {
      {"Midnight City", "M83"}, {"Intro", "The xx"}, {"Genesis", "Grimes"}, {"Tadow", "Masego & FKJ"}};
  static int song = 0;
  for (int i = 0; i < s_demo.media_count; i++) {
    HbMedia &m = s_demo.media[i];
    if (strcmp(m.id, id)) continue;
    if (!strcmp(action, "play") || !strcmp(action, "media_play")) cpy(m.state, sizeof m.state, "playing");
    else if (!strcmp(action, "pause") || !strcmp(action, "media_pause")) cpy(m.state, sizeof m.state, "paused");
    else if (!strcmp(action, "volume_set") && !isnan(volume)) m.volume = volume;
    else if (strstr(action, "next") || strstr(action, "previous")) {
      song = (song + (strstr(action, "next") ? 1 : 3)) % 4;
      cpy(m.title, sizeof m.title, SONGS[song][0]);
      cpy(m.artist, sizeof m.artist, SONGS[song][1]);
    }
    return true;
  }
  return false;
}

MacStats demo_sys(uint32_t now) {
  const float t = now / 1000.0f;
  MacStats m;
  m.cpu = 18 + (int)(10 * (1 + sinf(t / 7.0f)));
  m.ram = 54 + (int)(4 * sinf(t / 23.0f));
  m.disk = 61;
  m.therm = 0;
  m.bright = -1;
  return m;
}

// One sample agent: working (60 s) -> waiting (40 s) -> done (20 s), repeat.
bool demo_agents(uint32_t now, AgentsState &out, PopinEvent *popin) {
  static int last_phase = -1;
  memset(&out, 0, sizeof out);
  out.five_pct = 34, out.five_reset_min = 128, out.week_pct = 18, out.week_reset_min = 5200;
  out.today.runs = 6, out.today.mins = 134, out.today.edits = 23, out.today.commits = 9;
  cpy(out.today.hours, sizeof out.today.hours, "000000000124310242100000");
  const uint32_t t = (now / 1000) % 120;
  const int phase = t < 60 ? 0 : t < 100 ? 1 : 2;
  AgentInfo &a = out.sessions[0];
  cpy(a.id, sizeof a.id, "demo-session");
  cpy(a.repo, sizeof a.repo, "my-app");
  cpy(a.provider, sizeof a.provider, "claude");
  cpy(a.task, sizeof a.task, "my-app working");
  static const char *const STEPS[] = {"Edit ui.cpp", "Bash make", "Read face.cpp", "Thinking"};
  cpy(a.step, sizeof a.step,
      phase == 0 ? STEPS[(t / 8) % 4] : phase == 1 ? "Needs your input" : "Finished");
  a.state = phase == 0 ? AGENT_WORKING : phase == 1 ? AGENT_WAITING : AGENT_DONE;
  a.since = now / 1000 - t;
  a.run_s = phase == 2 ? 100 : (int)t;
  a.ago_s = phase == 2 ? (int)t - 100 : -1;
  a.edits = 3;
  if (phase == 2) cpy(a.result, sizeof a.result, "Fixed the login bug and added a test for it. All 42 tests pass.");
  out.count = 1;
  bool fire = false;
  if (popin && phase != last_phase && last_phase >= 0 && phase != 0) {
    memset(popin, 0, sizeof *popin);
    cpy(popin->kind, sizeof popin->kind, phase == 1 ? "agent_waiting" : "agent_done");
    cpy(popin->text, sizeof popin->text, phase == 1 ? "my-app needs input" : "my-app finished \xC2\xB7 2m");
    cpy(popin->mood, sizeof popin->mood, phase == 1 ? "surprised" : "happy");
    cpy(popin->target, sizeof popin->target, "crew");
    cpy(popin->id, sizeof popin->id, a.id);
    fire = true;
  }
  last_phase = phase;
  return fire;
}
