// Companion wire protocol -> UI (no Arduino deps): parses one newline-JSON message from the hub
// and hands it to movie_* / ui_on_* with the LVGL lock held. Compiled by the firmware
// (companion.cpp feeds it lines from the TCP link) and by the desktop simulator (tools/sim),
// so the simulator exercises exactly the parser that runs on the board.
#include "companion_proto.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ArduinoJson.h>
#include "board/lcd_bsp.h"
#include "movie.h"
#include "tile_types.h"
#include "ui.h"

#ifdef ARDUINO
#include <Arduino.h>
#define CP_LOG(...) Serial.printf(__VA_ARGS__)
#else
#define CP_LOG(...) printf(__VA_ARGS__)
#endif

#define UI_CALL(expr)          \
  do {                         \
    if (board_lvgl_lock(-1)) { \
      expr;                    \
      board_lvgl_unlock();     \
    }                          \
  } while (0)

static void copy(char *dst, size_t n, JsonVariantConst v) {
  const char *s = v | "";
  strlcpy(dst, s, n);
}

static uint32_t parse_hex(JsonVariantConst v, uint32_t fallback) {
  const char *s = v | "";
  if (!s || !s[0]) return fallback;
  return (uint32_t)strtoul(s[0] == '#' ? s + 1 : s, nullptr, 16);
}

void companion_handle_line(const char *line) {
  JsonDocument doc;
  if (deserializeJson(doc, line)) return;
  const char *t = doc["t"] | "";
  if (!strcmp(t, "np")) {
    NowPlaying np{};
    copy(np.state, sizeof np.state, doc["state"]);
    copy(np.title, sizeof np.title, doc["title"]);
    copy(np.sub, sizeof np.sub, doc["sub"]);
    copy(np.kind, sizeof np.kind, doc["kind"]);
    np.dur = doc["dur"] | 0.0f;
    np.pos = doc["pos"] | 0.0f;
    np.vol = doc["vol"] | -1;
    for (JsonObjectConst s : doc["seg"].as<JsonArrayConst>()) {
      if (np.seg_n >= 4) break;
      NowPlaying::Seg &g = np.seg[np.seg_n];
      copy(g.type, sizeof g.type, s["type"]);
      g.start = s["start"] | -1.0f;
      g.end = s["end"] | -1.0f;
      if (g.type[0] && g.start >= 0 && g.end > g.start) np.seg_n++;
    }
    CP_LOG("[companion] np %s \"%s\" %.0f/%.0f s\n", np.state, np.title, np.pos, np.dur);
    UI_CALL(movie_on_now_playing(np));
  } else if (!strcmp(t, "tick")) {
    float pos = doc["pos"] | 0.0f;
    char state[8];
    copy(state, sizeof state, doc["state"]);
    UI_CALL(movie_on_tick(pos, state));
  } else if (!strcmp(t, "sys")) {
    MacStats m{doc["cpu"] | -1, doc["ram"] | -1, doc["disk"] | -1, doc["therm"] | -1, doc["bright"] | -1};
    UI_CALL(ui_on_sys(m));
  } else if (!strcmp(t, "context")) {
    ContextState ctx{};
    copy(ctx.face, sizeof ctx.face, doc["face"]);
    copy(ctx.app, sizeof ctx.app, doc["app"]);
    copy(ctx.line, sizeof ctx.line, doc["line"]);
    ctx.progress = doc["progress"] | -1.0f;
    const char *acc = doc["accent"] | "#e07a5f";
    ctx.accent = (uint32_t)strtoul(acc[0] == '#' ? acc + 1 : acc, nullptr, 16);
    ctx.pin = doc["pin"] | false;
    UI_CALL(ui_on_context(ctx));
  } else if (!strcmp(t, "agents")) {
    AgentsState ag{};
    JsonVariantConst five = doc["limits"]["five_hour"], week = doc["limits"]["seven_day"], day = doc["today"];
    ag.five_pct = five["pct"] | -1, ag.five_reset_min = five["reset_min"] | -1;
    ag.week_pct = week["pct"] | -1, ag.week_reset_min = week["reset_min"] | -1;
    ag.today.runs = day["runs"] | -1, ag.today.mins = day["mins"] | 0;
    ag.today.edits = day["edits"] | 0, ag.today.commits = day["commits"] | -1;
    copy(ag.today.hours, sizeof ag.today.hours, day["hours"]);
    JsonArrayConst arr = doc["sessions"].as<JsonArrayConst>();
    int n = 0;
    for (JsonObjectConst o : arr) {
      if (n >= 4) break;
      AgentInfo &a = ag.sessions[n++];
      copy(a.id, sizeof a.id, o["id"]);
      copy(a.repo, sizeof a.repo, o["repo"]);
      copy(a.provider, sizeof a.provider, o["provider"]);
      copy(a.task, sizeof a.task, o["task"]);
      copy(a.step, sizeof a.step, o["step"]);
      const char *st = o["state"] | "working";
      a.state = !strcmp(st, "waiting") ? AGENT_WAITING
              : !strcmp(st, "done")    ? AGENT_DONE
              : !strcmp(st, "error")   ? AGENT_ERROR
                                       : AGENT_WORKING;
      a.since = o["since"] | 0u;
      copy(a.result, sizeof a.result, o["result"]);
      a.run_s = o["run_s"] | -1, a.ago_s = o["ago_s"] | -1;
      a.edits = o["edits"] | 0, a.bg = o["bg"] | 0;
    }
    ag.count = n;
    UI_CALL(ui_on_agents(ag));
  } else if (!strcmp(t, "event")) {
    PopinEvent ev{};
    copy(ev.kind, sizeof ev.kind, doc["kind"]);
    copy(ev.text, sizeof ev.text, doc["text"]);
    copy(ev.mood, sizeof ev.mood, doc["mood"]);
    copy(ev.target, sizeof ev.target, doc["target"]);
    copy(ev.id, sizeof ev.id, doc["id"]);
    UI_CALL(ui_on_event(ev));
  } else if (!strcmp(t, "theme")) {
    // {"t":"theme","accent":"#rrggbb","accent2":"#rrggbb"} or {"t":"theme","accent":null}
    const char *a = doc["accent"] | (const char *)nullptr;
    const char *b = doc["accent2"] | (const char *)nullptr;
    const bool set = a && a[0] == '#' && strlen(a) == 7;
    const uint32_t ca = set ? (uint32_t)strtoul(a + 1, nullptr, 16) : 0;
    const uint32_t cb = b && b[0] == '#' && strlen(b) == 7 ? (uint32_t)strtoul(b + 1, nullptr, 16) : ca;
    UI_CALL(ui_on_theme(ca, cb, set));
  } else if (!strcmp(t, "tiles_meta")) {
    int count = doc["count"] | 0;
    UI_CALL(ui_on_tiles_meta(count));
  } else if (!strcmp(t, "tile")) {
    TileData td{};
    copy(td.id, sizeof td.id, doc["id"]);
    td.idx = (uint8_t)(doc["idx"] | 0);
    td.total = (uint8_t)(doc["of"] | 1);
    const char *tpl = doc["tpl"] | "metric_ring";
    td.tpl = !strcmp(tpl, "quad_arcs")    ? TPL_QUAD_ARCS
           : !strcmp(tpl, "sparkline_kv") ? TPL_SPARKLINE_KV
           : !strcmp(tpl, "matrix_grid")  ? TPL_MATRIX_GRID
           : !strcmp(tpl, "button_ring")  ? TPL_BUTTON_RING
                                          : TPL_METRIC_RING;
    td.accent = parse_hex(doc["accent"], 0xe07a5f);
    td.pct = (int16_t)(doc["pct"] | 0);
    copy(td.title, sizeof td.title, doc["title"]);
    copy(td.metric, sizeof td.metric, doc["metric"]);
    copy(td.sub, sizeof td.sub, doc["sub"]);
    copy(td.spark, sizeof td.spark, doc["spark"]);
    copy(td.grid, sizeof td.grid, doc["grid"]);
    td.active_quad = (uint8_t)(doc["active"] | 1);

    JsonArrayConst rows = doc["rows"].as<JsonArrayConst>();
    int rn = 0;
    for (JsonArrayConst r : rows) {
      if (rn >= 3) break;
      copy(td.rows[rn].key, sizeof td.rows[rn].key, r[0]);
      copy(td.rows[rn].val, sizeof td.rows[rn].val, r[1]);
      td.rows[rn].col = parse_hex(r[2], 0x34d399);
      rn++;
    }
    td.row_count = (uint8_t)rn;

    JsonArrayConst btns = doc["buttons"].as<JsonArrayConst>();
    int bn = 0;
    for (JsonArrayConst b : btns) {
      if (bn >= 5) break;
      copy(td.buttons[bn].label, sizeof td.buttons[bn].label, b[0]);
      copy(td.buttons[bn].action, sizeof td.buttons[bn].action, b[1]);
      td.buttons[bn].col = parse_hex(b[2], 0x5fd4e6);
      bn++;
    }
    td.btn_count = (uint8_t)bn;

    JsonArrayConst lbls = doc["labels"].as<JsonArrayConst>();
    JsonArrayConst cols = doc["colors"].as<JsonArrayConst>();
    for (int i = 0; i < 4; i++) {
      copy(td.labels[i], sizeof td.labels[i], lbls[i]);
      td.colors[i] = parse_hex(cols[i], 0xf2994a);
    }
    UI_CALL(ui_on_tile(td));
  } else if (!strcmp(t, "voice")) {
    // {"t":"voice","state":"wake"|"listening"|"thinking"|"speaking"|"idle"}
    const char *state = doc["state"] | "idle";
    UI_CALL(ui_on_voice(state));
  } else if (!strcmp(t, "mood")) {
    // reserved: superseded by v2 event
  }
}

