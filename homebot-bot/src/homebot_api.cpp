#include "homebot_api.h"
#include <WiFi.h>
#include <WiFiMulti.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "ui.h"
#include "board/lcd_bsp.h"
#include "board/imu.h"
#include "settings.h"
#include "demo.h"
#include "provision.h"

enum class JobType : uint8_t { Refresh, LoadActions, SetPower, SetLight, SetFanMode, Media, RunAction, Chat, SetColor };

struct HbJob {
  JobType type;
  EntityKind kind;
  char id[48];
  int value;       // SetPower: 0/1, SetLight: brightness (0 = off), Media: volume x1000 (-1 = none)
  bool flag;       // RunAction: is_scene
  uint32_t rgb;    // SetColor (value = kelvin, 0 = use rgb)
  char text[200];  // Chat message / fan mode
};

static QueueHandle_t s_net_q = nullptr;  // control + refresh
static QueueHandle_t s_ai_q = nullptr;   // chat + skill runs (slow)
static volatile bool s_chat_busy = false;
static volatile uint32_t s_refresh_at = 0;  // millis() of a scheduled follow-up refresh, 0 = none
static HbSnapshot s_snap;                   // owned by the net task

#define UI_CALL(expr)          \
  do {                         \
    if (board_lvgl_lock(-1)) { \
      expr;                    \
      board_lvgl_unlock();     \
    }                          \
  } while (0)

static String base_url() { return String("http://") + settings().hb_host + ":" + String(settings().hb_port); }

// Returns HTTP status (<0 on transport error); body in `out`.
// HTTPClient::setTimeout takes a uint16_t, so timeouts are capped at 65 s.
static int http_request(HTTPClient &http, const char *method, const String &path, const String &body,
                        String &out, uint32_t timeout_ms, bool auth = true) {
  if (WiFi.status() != WL_CONNECTED) return -1;
  http.setTimeout((uint16_t)min<uint32_t>(timeout_ms, 65000));
  http.setConnectTimeout(3000);
  if (!http.begin(base_url() + path)) return -2;
  if (auth) http.addHeader("X-API-Key", settings().hb_key);
  http.addHeader("Accept", "application/json");
  int code;
  if (strcmp(method, "GET") == 0) {
    code = http.GET();
  } else {
    http.addHeader("Content-Type", "application/json");
    code = http.sendRequest(method, body.length() ? body : String("{}"));
  }
  if (code > 0) out = http.getString();
  http.end();
  return code;
}

static void copy_str(char *dst, size_t n, const char *src) { strlcpy(dst, src ? src : "", n); }

static bool is_on(const char *state) {
  return state && (!strcmp(state, "on") || !strcmp(state, "true") || !strcmp(state, "1") ||
                   !strcmp(state, "1.0") || !strcmp(state, "online"));
}

static void schedule_refresh(uint32_t delay_ms) {
  uint32_t at = millis() + delay_ms;
  s_refresh_at = at ? at : 1;
}

// ---------- refresh ----------

static void parse_domain(JsonArrayConst list, EntityKind kind) {
  for (JsonObjectConst e : list) {
    if (s_snap.entity_count >= HB_MAX_ENTITIES) return;
    HbEntity &d = s_snap.entities[s_snap.entity_count++];
    copy_str(d.id, sizeof d.id, e["entity_id"]);
    copy_str(d.name, sizeof d.name, e["friendly_name"] | (const char *)e["entity_id"]);
    d.kind = kind;
    d.on = is_on(e["state"]);
    d.brightness = e["brightness"].is<int>() ? e["brightness"].as<int>() : -1;
    // HomeBot passes brightness through per plugin: Tapo (L5xx bulbs) use 1-100, WiZ 1-255.
    const char *model = e["attributes"]["model"] | "";
    d.bmax = (model[0] == 'L' && isdigit((unsigned char)model[1])) ? 100 : 255;
    d.power = e["power"].is<float>() ? e["power"].as<float>() : NAN;
    copy_str(d.mode, sizeof d.mode, e["attributes"]["mode"] | "");
    if (kind == EntityKind::Fan && e["pm25"].is<int>()) s_snap.pm25 = e["pm25"].as<int>();
    // Colour: only offer what HomeBot can actually do for this bulb (Tapo: temperature only).
    d.caps = 0;
    d.kelvin = -1;
    if (kind == EntityKind::Light) {
      JsonObjectConst a = e["attributes"];
      for (const char *k : {"color_temp_kelvin", "colortemp", "color_temp"}) {
        if (a[k].isUnbound()) continue;
        d.caps |= HB_CAP_TEMP;
        if (a[k].is<int>() && d.kelvin < 0) d.kelvin = a[k].as<int>();
      }
      for (JsonVariantConst f : a["supported_features"].as<JsonArrayConst>()) {
        const char *s = f | "";
        if (!strcmp(s, "rgb")) d.caps |= HB_CAP_RGB;
        if (!strcmp(s, "color_temp")) d.caps |= HB_CAP_TEMP;
      }
    }
  }
}

static void job_refresh(HTTPClient &http) {
  if (settings_demo()) {
    demo_snapshot(s_snap);
    UI_CALL({
      ui_on_snapshot(s_snap);
      ui_on_status("Demo", true);
    });
    return;
  }
  if (!settings_has_homebot()) {  // companion only: no HomeBot to ask
    UI_CALL(ui_on_status(hb_wifi_connected() ? "No HomeBot" : "No Wi-Fi", hb_wifi_connected()));
    return;
  }
  String body;
  int code = http_request(http, "GET", "/api/entities", "", body, HB_HTTP_TIMEOUT_MS);
  static int last_code = 0;  // log only changes, so the serial log shows outages and recoveries
  if (code != last_code) {
    Serial.printf("[homebot] /api/entities -> %d\n", code);
    last_code = code;
  }
  if (code != 200) {
    UI_CALL(ui_on_status(code == 401 ? "API key rejected" : "HomeBot offline", false));
    return;
  }

  // Keep only what the bot shows; the full payload is ~25 KB.
  JsonDocument filter;
  const char *domains[] = {"light", "switch", "fan", "sensor", "media_player", "binary_sensor"};
  for (const char *d : domains) {
    JsonObject f = filter["domains"][d]["entities"].add<JsonObject>();
    f["entity_id"] = true;
    f["friendly_name"] = true;
    f["state"] = true;
    f["brightness"] = true;
    f["power"] = true;
    f["pm25"] = true;
    f["attributes"]["mode"] = true;
    f["attributes"]["model"] = true;
    f["attributes"]["media_title"] = true;
    f["attributes"]["media_artist"] = true;
    f["attributes"]["volume_level"] = true;
    f["attributes"]["open"] = true;
    f["attributes"]["color_temp"] = true;          // Tapo: kelvin
    f["attributes"]["color_temp_kelvin"] = true;   // WiZ
    f["attributes"]["colortemp"] = true;
    f["attributes"]["supported_features"] = true;  // WiZ: ["brightness", "color_temp", "rgb"]
  }
  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) {
    UI_CALL(ui_on_status("Bad reply from HomeBot", false));
    return;
  }

  s_snap = HbSnapshot();
  JsonObjectConst dom = doc["domains"];
  parse_domain(dom["light"]["entities"], EntityKind::Light);
  parse_domain(dom["switch"]["entities"], EntityKind::Switch);
  parse_domain(dom["fan"]["entities"], EntityKind::Fan);
  for (JsonObjectConst e : dom["sensor"]["entities"].as<JsonArrayConst>()) {
    const char *id = e["entity_id"] | "";
    const char *st = e["state"] | "";
    float v = atof(st);
    if (!strncmp(id, "sensor.printer_", 15)) {
      const char *k = id + 15;
      if (!strcmp(k, "status")) copy_str(s_snap.printer_status, sizeof s_snap.printer_status, st);
      else if (!strcmp(k, "progress")) s_snap.printer_progress = v;
      else if (!strcmp(k, "remaining_time")) s_snap.printer_remaining = (int)v;
      else if (!strcmp(k, "nozzle_temperature")) s_snap.nozzle_temp = v;
      else if (!strcmp(k, "bed_temperature")) s_snap.bed_temp = v;
    } else if (!strcmp(id, "sensor.deco_connected_clients")) {
      s_snap.net_clients = (int)v;
    } else if (!strcmp(id, "sensor.deco_download_speed")) {
      s_snap.net_down = v;
    } else if (!strcmp(id, "sensor.deco_upload_speed")) {
      s_snap.net_up = v;
    } else if (!strcmp(id, "sensor.air_purifier_pm25")) {
      s_snap.pm25 = (int)(v + 0.5f);  // live sensor beats the purifier's cached attribute
    } else if (strstr(id, "air_purifier")) {
      continue;  // purifier's own temp/humidity sit next to its filter, not the room
    } else if (isnan(s_snap.temperature) && strstr(id, "temperature")) {
      s_snap.temperature = v;
    } else if (isnan(s_snap.humidity) && strstr(id, "humidity")) {
      s_snap.humidity = v;
    }
  }
  for (JsonObjectConst e : dom["binary_sensor"]["entities"].as<JsonArrayConst>()) {
    const char *id = e["entity_id"] | "";
    if (strstr(id, "door") && e["attributes"]["open"].is<bool>()) {
      s_snap.door_known = true;
      s_snap.door_open = s_snap.door_open || e["attributes"]["open"].as<bool>();
    }
  }
  for (JsonObjectConst e : dom["media_player"]["entities"].as<JsonArrayConst>()) {
    const char *id = e["entity_id"] | "";
    // Skip headphones and the watch app: they're Alexa endpoints, not speakers.
    if (strstr(id, "wh_1000") || strstr(id, "wearos")) continue;
    if (s_snap.media_count >= HB_MAX_MEDIA) break;
    HbMedia &m = s_snap.media[s_snap.media_count++];
    copy_str(m.id, sizeof m.id, id);
    const char *name = e["friendly_name"] | id;
    if (!strncmp(name, "Kanak's ", 8)) name += 8;  // "Kanak's Echo Dot" -> "Echo Dot"
    copy_str(m.name, sizeof m.name, name);
    copy_str(m.state, sizeof m.state, e["state"] | "idle");
    copy_str(m.title, sizeof m.title, e["attributes"]["media_title"] | "");
    copy_str(m.artist, sizeof m.artist, e["attributes"]["media_artist"] | "");
    m.volume = e["attributes"]["volume_level"].is<float>() ? e["attributes"]["volume_level"].as<float>() : NAN;
  }

  UI_CALL({
    ui_on_snapshot(s_snap);
    ui_on_status("HomeBot", true);
  });
}

static void job_load_actions(HTTPClient &http) {
  static HbAction actions[HB_MAX_ACTIONS];
  int n = 0;
  String body;
  if (settings_demo()) {
    const HbAction *d = demo_actions(&n);
    UI_CALL(ui_on_actions(d, n));
    return;
  }
  if (!settings_has_homebot()) return;

  if (http_request(http, "GET", "/api/scenes", "", body, HB_HTTP_TIMEOUT_MS) == 200) {
    JsonDocument doc;
    if (!deserializeJson(doc, body)) {
      for (JsonObjectConst s : doc["scenes"].as<JsonArrayConst>()) {
        if (n >= HB_MAX_ACTIONS) break;
        copy_str(actions[n].id, sizeof actions[n].id, s["id"] | "");
        copy_str(actions[n].name, sizeof actions[n].name, s["name"] | "Scene");
        actions[n++].is_scene = true;
      }
    }
  }

  // /api/skills returns a bare list. Only active skills can be executed.
  if (http_request(http, "GET", "/api/skills", "", body, HB_HTTP_TIMEOUT_MS) == 200) {
    JsonDocument filter;
    JsonObject f = filter.add<JsonObject>();
    f["id"] = true;
    f["name"] = true;
    f["active"] = true;
    JsonDocument doc;
    if (!deserializeJson(doc, body, DeserializationOption::Filter(filter))) {
      for (JsonObjectConst s : doc.as<JsonArrayConst>()) {
        if (n >= HB_MAX_ACTIONS) break;
        if (!(s["active"] | true)) continue;
        copy_str(actions[n].id, sizeof actions[n].id, s["id"] | "");
        copy_str(actions[n].name, sizeof actions[n].name, s["name"] | "Skill");
        actions[n++].is_scene = false;
      }
    }
  }

  UI_CALL(ui_on_actions(actions, n));
}

// ---------- control ----------

static bool demo_control(const HbJob &j) {
  switch (j.type) {
    case JobType::SetPower: return demo_power(j.id, j.value);
    case JobType::SetLight: return demo_light(j.id, j.value);
    case JobType::SetColor: return demo_color(j.id, j.value, j.rgb);
    case JobType::SetFanMode: return demo_fan(j.id, j.text);
    case JobType::Media: return demo_media(j.id, j.text, j.value >= 0 ? j.value / 1000.0f : NAN);
    default: return false;
  }
}

static void job_control(HTTPClient &http, const HbJob &j) {
  if (settings_demo()) {
    bool ok = demo_control(j);
    UI_CALL(ui_on_control_done(j.id, ok));
    schedule_refresh(150);
    return;
  }
  String path = String("/api/entities/") + j.id;
  String payload, body;
  JsonDocument req;
  switch (j.type) {
    case JobType::SetPower:
      if (j.kind == EntityKind::Light) {
        path += "/light";
        req["state"] = j.value ? "on" : "off";
      } else {
        path += "/action";
        req["action"] = j.value ? "turn_on" : "turn_off";
      }
      break;
    case JobType::SetLight:
      path += "/light";
      req["state"] = j.value > 0 ? "on" : "off";
      if (j.value > 0) req["brightness"] = j.value;  // already on the device's own scale
      break;
    case JobType::SetColor:
      path += "/light";
      req["state"] = "on";
      if (j.value > 0) {
        req["color_temp_kelvin"] = j.value;
      } else {
        JsonArray c = req["rgb_color"].to<JsonArray>();
        c.add((j.rgb >> 16) & 255), c.add((j.rgb >> 8) & 255), c.add(j.rgb & 255);
      }
      break;
    case JobType::SetFanMode:
      path += "/climate";
      req["mode"] = j.text;
      break;
    case JobType::Media:
      path += "/action";
      req["action"] = j.text;
      if (j.value >= 0) req["params"]["volume_level"] = j.value / 1000.0f;
      break;
    default:
      return;
  }
  serializeJson(req, payload);
  uint32_t t0 = millis();
  int code = http_request(http, "POST", path, payload, body, HB_HTTP_TIMEOUT_MS);
  Serial.printf("[homebot] %s -> %d in %lu ms\n", path.c_str(), code, (unsigned long)(millis() - t0));
  bool ok = code == 200;
  UI_CALL(ui_on_control_done(j.id, ok));
  // Give the device a moment to report its new state before re-reading it.
  schedule_refresh(ok ? 1500 : 200);
}

// ---------- AI task: chat + skills ----------

static void job_chat(HTTPClient &http, const HbJob &j) {
  if (!settings_has_homebot()) {
    s_chat_busy = false;
    UI_CALL(ui_on_chat_reply(settings_demo() ? "Demo mode: connect a HomeBot server in setup to chat." : "No HomeBot server set up.", false));
    return;
  }
  JsonDocument req;
  req["message"] = j.text;
  req["session_id"] = HB_CHAT_SESSION;
  String payload, body;
  serializeJson(req, payload);
  int code = http_request(http, "POST", "/api/chat", payload, body, HB_CHAT_TIMEOUT_MS);

  String reply;
  bool ok = false;
  if (code == 200) {
    JsonDocument filter;
    filter["response"] = true;
    JsonDocument doc;
    if (!deserializeJson(doc, body, DeserializationOption::Filter(filter))) {
      reply = doc["response"] | "";
      ok = true;
    }
  }
  if (!ok) reply = code < 0 ? "I can't reach HomeBot right now." : "HomeBot hit an error (" + String(code) + ").";
  s_chat_busy = false;
  UI_CALL(ui_on_chat_reply(reply.c_str(), ok));
  if (ok) schedule_refresh(300);  // the assistant may have changed devices
}

static void job_run_action(HTTPClient &http, const HbJob &j) {
  if (settings_demo()) {
    vTaskDelay(pdMS_TO_TICKS(600));
    UI_CALL(ui_on_action_done(j.id, true));
    return;
  }
  String path = j.flag ? String("/api/scenes/") + j.id + "/activate" : String("/api/skills/") + j.id + "/execute";
  String body;
  int code = http_request(http, "POST", path, "", body, HB_CHAT_TIMEOUT_MS);
  UI_CALL(ui_on_action_done(j.id, code == 200));
  schedule_refresh(300);
}

static void ai_task(void *) {
  HTTPClient http;
  HbJob job;
  for (;;) {
    if (xQueueReceive(s_ai_q, &job, portMAX_DELAY) != pdTRUE) continue;
    if (job.type == JobType::Chat) job_chat(http, job);
    else job_run_action(http, job);
  }
}

// ---------- net task ----------

static WiFiMulti s_wifi_multi;
static bool s_wifi_multi_init = false;
static uint32_t s_last_wifi_attempt = 0;

static void connect_wifi() {
  if (WiFi.status() == WL_CONNECTED) return;
  uint32_t now = millis();
  // While the setup network is up, a station scan or probe takes the one radio off its channel and
  // drops phones joined to it: retry rarely then.
  const uint32_t retry_ms = provision_ap_active() ? 60000 : 5000;
  if (s_last_wifi_attempt && (now - s_last_wifi_attempt < retry_ms)) return;
  s_last_wifi_attempt = now;

  if (!settings_has_wifi()) {  // fresh board: the setup portal / Improv brings the network
    static bool told = false;
    if (!told) UI_CALL(ui_on_status(settings_demo() ? "Demo" : "Set up Wi-Fi", settings_demo()));
    told = true;
    return;
  }
  if (!settings_demo()) UI_CALL(ui_on_status("Connecting...", false));
  WiFi.mode(provision_ap_active() ? WIFI_AP_STA : WIFI_STA);
  WiFi.setHostname("homebot-bot");
  WiFi.setSleep(false);  // modem sleep adds 100+ ms to every request

  if (!s_wifi_multi_init) {
    if (settings().wifi_ssid[0]) {
      s_wifi_multi.addAP(settings().wifi_ssid, settings().wifi_pass);
      Serial.printf("[homebot] configured Wi-Fi AP: %s (saved)\n", settings().wifi_ssid);
    }
#ifndef HB_PUBLIC_BUILD
    for (size_t i = 0; i < WIFI_NETWORKS_COUNT; i++) {
      const auto &net = WIFI_NETWORKS[i];
      if (net.ssid && net.ssid[0]) {
        s_wifi_multi.addAP(net.ssid, net.pass);
        Serial.printf("[homebot] configured Wi-Fi AP: %s\n", net.ssid);
      }
    }
#endif
    s_wifi_multi_init = true;
  }

  // WiFiMulti scans and connects to the best visible configured AP
  uint8_t status = s_wifi_multi.run(5000);

  // If scan didn't find the network (e.g. mobile hotspot that didn't broadcast beacon),
  // fallback to direct connection probe for each configured network
  if (status != WL_CONNECTED) {
    for (size_t i = 0; i < WIFI_NETWORKS_COUNT + 1; i++) {
      WifiCredential net = {settings().wifi_ssid, settings().wifi_pass};
#ifndef HB_PUBLIC_BUILD
      if (i > 0) net = WIFI_NETWORKS[i - 1];
#else
      if (i > 0) break;
#endif
      if (!net.ssid || !net.ssid[0] || settings_placeholder(net.ssid)) continue;
      Serial.printf("[homebot] probing Wi-Fi: %s...\n", net.ssid);
      WiFi.disconnect(false, false);
      vTaskDelay(pdMS_TO_TICKS(50));
      WiFi.begin(net.ssid, net.pass);
      for (int w = 0; w < 20 && WiFi.status() != WL_CONNECTED; w++) {
        vTaskDelay(pdMS_TO_TICKS(200));
      }
      if (WiFi.status() == WL_CONNECTED) {
        break;
      }
    }
  }

  if (WiFi.status() == WL_CONNECTED) {
    s_last_wifi_attempt = 0;
    configTzTime(settings().tz, "pool.ntp.org", "time.google.com");
    Serial.printf("[homebot] connected to %s (%s)\n", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
    if (!settings_demo()) UI_CALL(ui_on_status("HomeBot", true));
    provision_on_wifi();
  } else {
    Serial.println("[homebot] no known Wi-Fi connected");
    if (!settings_demo()) UI_CALL(ui_on_status("No Wi-Fi", false));
  }
}

// Demo mode has no companion: feed the Mac rings and the Crew card from the sample data.
static void demo_companion_tick() {
  static uint32_t last = 0;
  const uint32_t now = millis();
  if (last && now - last < 2000) return;
  last = now;
  AgentsState ag;
  PopinEvent ev;
  const bool pop = demo_agents(now, ag, &ev);
  const MacStats m = demo_sys(now);
  UI_CALL({
    ui_on_sys(m);
    ui_on_agents(ag);
    if (pop) ui_on_event(ev);
  });
}

static void net_task(void *) {
  HTTPClient http;
  connect_wifi();
  if (settings_demo()) {
    job_refresh(http);
    job_load_actions(http);
  } else if (WiFi.status() == WL_CONNECTED) {
    String body;
    int code = http_request(http, "GET", "/api/health", "", body, HB_HTTP_TIMEOUT_MS, false);
    Serial.printf("[homebot] health %d, internal heap free with Wi-Fi: %u\n", code,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    float ax, ay, az;
    if (imu_read(&ax, &ay, &az)) Serial.printf("[homebot] accel g: %.2f %.2f %.2f\n", ax, ay, az);
    job_refresh(http);
    job_load_actions(http);
  }

  uint32_t last_poll = millis();
  HbJob job;
  for (;;) {
    if (xQueueReceive(s_net_q, &job, pdMS_TO_TICKS(100)) == pdTRUE) {
      connect_wifi();
      switch (job.type) {
        case JobType::Refresh: job_refresh(http); last_poll = millis(); break;
        case JobType::LoadActions: job_load_actions(http); break;
        default: job_control(http, job); break;
      }
      continue;
    }
    if (settings_demo()) demo_companion_tick();
    uint32_t at = s_refresh_at;
    bool due = (at && (int32_t)(millis() - at) >= 0) ||
               (ui_is_awake() && millis() - last_poll > HB_POLL_INTERVAL_MS);
    if (due) {
      s_refresh_at = 0;
      connect_wifi();
      job_refresh(http);
      last_poll = millis();
    }
  }
}

void hb_begin() {
  s_net_q = xQueueCreate(12, sizeof(HbJob));
  s_ai_q = xQueueCreate(4, sizeof(HbJob));
  xTaskCreatePinnedToCore(net_task, "homebot_net", 12 * 1024, nullptr, 3, nullptr, 0);
  xTaskCreatePinnedToCore(ai_task, "homebot_ai", 10 * 1024, nullptr, 2, nullptr, 0);
}

bool hb_wifi_connected() { return WiFi.status() == WL_CONNECTED; }

static HbJob make_job(JobType t, const char *id = "") {
  HbJob j{};
  j.type = t;
  copy_str(j.id, sizeof j.id, id);
  return j;
}

// Controls jump the queue so a tap never waits behind a refresh.
static void post_control(const HbJob &j) {
  if (xQueueSendToFront(s_net_q, &j, 0) != pdTRUE) ui_on_control_done(j.id, false);
}

void hb_set_power(const HbEntity &e, bool on) {
  if (hb_metered_only(e)) {  // never, from any screen: see HB_METERED_ONLY
    Serial.printf("[hb] refused power %s: metered-only\n", e.id);
    return;
  }
  HbJob j = make_job(JobType::SetPower, e.id);
  j.kind = e.kind;
  j.value = on;
  post_control(j);
}

void hb_set_light(const char *id, int brightness) {
  HbJob j = make_job(JobType::SetLight, id);
  j.kind = EntityKind::Light;
  j.value = brightness;
  post_control(j);
}

void hb_set_color(const char *id, int kelvin, uint32_t rgb) {
  HbJob j = make_job(JobType::SetColor, id);
  j.kind = EntityKind::Light;
  j.value = kelvin;
  j.rgb = rgb;
  post_control(j);
}

void hb_set_fan_mode(const char *id, const char *mode) {
  HbJob j = make_job(JobType::SetFanMode, id);
  copy_str(j.text, sizeof j.text, mode);
  post_control(j);
}

void hb_media(const char *id, const char *action, float volume) {
  HbJob j = make_job(JobType::Media, id);
  copy_str(j.text, sizeof j.text, action);
  j.value = isnan(volume) ? -1 : (int)(volume * 1000);
  post_control(j);
}

void hb_refresh() {
  HbJob j = make_job(JobType::Refresh);
  xQueueSend(s_net_q, &j, 0);
}

void hb_load_actions() {
  HbJob j = make_job(JobType::LoadActions);
  xQueueSend(s_net_q, &j, 0);
}

void hb_run_action(const HbAction &a) {
  HbJob j = make_job(JobType::RunAction, a.id);
  j.flag = a.is_scene;
  if (xQueueSend(s_ai_q, &j, 0) != pdTRUE) ui_on_action_done(a.id, false);
}

bool hb_chat(const char *message) {
  if (s_chat_busy) return false;
  HbJob j = make_job(JobType::Chat);
  copy_str(j.text, sizeof j.text, message);
  if (xQueueSend(s_ai_q, &j, 0) != pdTRUE) return false;
  s_chat_busy = true;
  return true;
}
