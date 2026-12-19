// HomeBot Companion link. See companion.h.
#include "companion.h"
#include "companion_proto.h"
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
            else companion_handle_line(line);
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
