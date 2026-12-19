// HomeBot Companion link. See companion.h.
#include "companion.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoJson.h>
#include "config.h"
#include "board/lcd_bsp.h"
#include "movie.h"
#include "tile_types.h"
#include "ui.h"

#ifndef COMPANION_TOKEN
#define COMPANION_TOKEN ""
#endif
#ifndef COMPANION_HOST
#define COMPANION_HOST HOMEBOT_HOST
#endif
#ifndef COMPANION_PORT
#define COMPANION_PORT 8345
#endif
#define HB_FW "homebot-bot watch-os 2.1"

#define LINE_MAX 1536
#define DEAD_MS 45000  // the hub pings every 15 s

struct OutMsg {
  char json[96];
};

static QueueHandle_t s_out;
static volatile bool s_connected;
static bool s_mdns_started;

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

static void handle(const char *line) {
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
    Serial.printf("[companion] np %s \"%s\" %.0f/%.0f s\n", np.state, np.title, np.pos, np.dur);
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
    ag.usage_pct = doc["usage"]["pct"] | -1;
    ag.resets_in_min = doc["usage"]["resets_in_min"] | -1;
    ag.gemini_usage_pct = doc["gemini_usage"]["pct"] | -1;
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
  } else if (!strcmp(t, "mood")) {
    // reserved: superseded by v2 event
  }
}

static bool send_now(WiFiClient &c, const char *json) {
  size_t n = strlen(json);
  return c.write((const uint8_t *)json, n) == n && c.write('\n') == 1;
}

static bool dial(WiFiClient &c) {
  c.setTimeout(3);
  if (c.connect(COMPANION_HOST, COMPANION_PORT, 3000)) return true;
  // Not at the configured address: ask Bonjour.
  if (!s_mdns_started) s_mdns_started = MDNS.begin("homebot-bot");
  if (!s_mdns_started) return false;
  int n = MDNS.queryService("homebot-companion", "tcp");
  for (int i = 0; i < n; i++) {
    IPAddress ip = MDNS.address(i);
    uint16_t port = MDNS.port(i);
    Serial.printf("[companion] found via mDNS: %s:%u\n", ip.toString().c_str(), port);
    if (c.connect(ip, port, 3000)) return true;
  }
  return false;
}

static void link_task(void *) {
  static char line[LINE_MAX];
  uint32_t backoff = 2000;
  WiFiClient c;
  for (;;) {
    if (WiFi.status() != WL_CONNECTED) {
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
    const unsigned heap_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (!dial(c)) {
      Serial.printf("[companion] no companion at %s:%d, retry in %lu s\n", COMPANION_HOST, COMPANION_PORT,
                    (unsigned long)(backoff / 1000));
      vTaskDelay(pdMS_TO_TICKS(backoff));
      backoff = min<uint32_t>(backoff * 2, 30000);
      continue;
    }
    c.setNoDelay(true);
    char hello[200];
    snprintf(hello, sizeof hello, "{\"t\":\"hello\",\"role\":\"board\",\"token\":\"%s\",\"fw\":\"%s\",\"w\":466,\"h\":466}",
             COMPANION_TOKEN, HB_FW);
    send_now(c, hello);
    Serial.printf("[companion] connected to %s, internal heap free %u (was %u before dialing)\n",
                  c.remoteIP().toString().c_str(), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_before);
    s_connected = true;
    backoff = 2000;
    UI_CALL(movie_on_link(true));
    size_t len = 0;
    uint32_t last_rx = millis();
    OutMsg m;
    while (c.connected()) {
      while (xQueueReceive(s_out, &m, 0) == pdTRUE) send_now(c, m.json);
      int avail = c.available();
      if (avail <= 0) {
        if (millis() - last_rx > DEAD_MS) {
          Serial.println("[companion] link silent, reconnecting");
          break;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
        continue;
      }
      last_rx = millis();
      while (avail-- > 0) {
        int ch = c.read();
        if (ch < 0) break;
        if (ch == '\n') {
          line[len] = 0;
          if (len) {
            if (!strncmp(line, "{\"t\":\"ping\"", 11)) send_now(c, "{\"t\":\"pong\"}");
            else handle(line);
          }
          len = 0;
        } else if (len < LINE_MAX - 1) {
          line[len++] = (char)ch;
        } else {
          len = 0;  // oversized line: drop it
        }
      }
    }
    c.stop();
    s_connected = false;
    Serial.println("[companion] disconnected");
    UI_CALL(movie_on_link(false));
    vTaskDelay(pdMS_TO_TICKS(backoff));
  }
}

void companion_begin() {
  if (!COMPANION_TOKEN[0]) {
    Serial.println("[companion] no COMPANION_TOKEN in secrets.h, movie mode off");
    return;
  }
  s_out = xQueueCreate(8, sizeof(OutMsg));
  // Internal RAM: lwIP asserts if a socket call runs on a PSRAM stack.
  xTaskCreatePinnedToCore(link_task, "companion", 5 * 1024, nullptr, 2, nullptr, 0);
}

bool companion_connected() { return s_connected; }

static void post(const char *json) {
  if (!s_out || !s_connected) return;
  OutMsg m;
  strlcpy(m.json, json, sizeof m.json);
  xQueueSend(s_out, &m, 0);
}

void companion_cmd(const char *a, float v) {
  char b[96];
  if (isnan(v)) snprintf(b, sizeof b, "{\"t\":\"cmd\",\"a\":\"%s\"}", a);
  else snprintf(b, sizeof b, "{\"t\":\"cmd\",\"a\":\"%s\",\"v\":%.1f}", a, v);
  post(b);
}

void companion_ambience(const char *preset) {
  char b[96];
  snprintf(b, sizeof b, "{\"t\":\"amb\",\"preset\":\"%s\"}", preset);
  post(b);
}

void companion_focus_session(const char *session_id) {
  if (!session_id || !session_id[0]) return;
  char b[96];
  snprintf(b, sizeof b, "{\"t\":\"focus_session\",\"id\":\"%s\"}", session_id);
  post(b);
}

void companion_tile_action(const char *tile_id, const char *action_id) {
  if (!tile_id || !tile_id[0] || !action_id || !action_id[0]) return;
  char b[96];
  snprintf(b, sizeof b, "{\"t\":\"tile_action\",\"tile\":\"%s\",\"a\":\"%s\"}", tile_id, action_id);
  post(b);
}

void companion_lock(const char *face) {
  char b[96];
  if (face && face[0]) snprintf(b, sizeof b, "{\"t\":\"lock\",\"face\":\"%s\"}", face);
  else snprintf(b, sizeof b, "{\"t\":\"lock\",\"face\":null}");
  post(b);
}

void companion_seen(const char *kind) {
  if (!kind || !kind[0]) return;
  char b[96];
  snprintf(b, sizeof b, "{\"t\":\"seen\",\"kind\":\"%s\"}", kind);
  post(b);
}
