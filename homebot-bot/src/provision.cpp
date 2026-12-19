// Provisioning: Improv Serial, setup network + captive settings page, LAN settings page, OTA.
// See provision.h. Everything runs on one task ("provision"), so the web server, DNS, OTA and the
// serial parser never race each other.
#include "provision.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <Update.h>
#include "config.h"
#include "settings.h"
#include "setup_screen.h"
#include "imu_stream.h"
#include "board/lcd_bsp.h"

#define AP_IP_STR "192.168.4.1"
#define SETUP_WINDOW_MS (10UL * 60 * 1000)   // BOOT-held setup: network + open page
#define AUTO_AP_NO_WIFI_MS 6000              // fresh board: open setup shortly after boot
#define AUTO_AP_LOST_MS (2UL * 60 * 1000)    // configured but never connected since boot
#define AUTO_AP_LINGER_MS 60000              // auto network closes this long after the station connects

#define UI_CALL(expr)          \
  do {                         \
    if (board_lvgl_lock(-1)) { \
      expr;                    \
      board_lvgl_unlock();     \
    }                          \
  } while (0)

static WebServer s_web(80);
static DNSServer s_dns;
static bool s_web_on, s_ota_on, s_sta_up, s_ever_connected;
static volatile bool s_ap, s_setup_req, s_close_req;
static bool s_setup_mode;          // user asked (BOOT): page open on the LAN too, until s_setup_until
static uint32_t s_setup_until, s_sta_up_at;
static char s_ap_ssid[24], s_ap_pass[12];
static SemaphoreHandle_t s_mdns_mx;
static bool s_mdns;
static bool s_restart_pending;
static uint32_t s_restart_at;

// ---------- mDNS (shared with the companion link) ----------

bool provision_mdns() {
  if (!s_mdns_mx) return false;
  xSemaphoreTake(s_mdns_mx, portMAX_DELAY);
  if (!s_mdns && WiFi.status() == WL_CONNECTED && MDNS.begin("homebot-bot")) {
    s_mdns = true;
    MDNS.addService("http", "tcp", 80);
  }
  const bool ok = s_mdns;
  xSemaphoreGive(s_mdns_mx);
  return ok;
}

// ---------- access rules ----------

static bool has_secrets() { return settings().hb_key[0] || settings().comp_token[0]; }

static bool via_ap() { return s_ap && s_web.client().localIP() == WiFi.softAPIP(); }

// Only our own names: blocks DNS rebinding (a page on evil.example re-pointed at the board's IP).
static bool host_ok() {
  String h = s_web.hostHeader();
  const int colon = h.indexOf(':');
  if (colon >= 0) h = h.substring(0, colon);
  h.toLowerCase();
  return h == AP_IP_STR || h == "homebot-bot.local" || h == "homebot-bot" ||
         (WiFi.status() == WL_CONNECTED && h == WiFi.localIP().toString());
}

// Cross-site POSTs (a web page posting to homebot-bot.local in the background) carry another Origin.
// Browsers always send Origin on POST; tools like curl send none, which is fine (they are not a browser
// riding on a logged-in session).
static bool origin_ok() {
  if (!s_web.hasHeader("Origin")) return true;
  String o = s_web.header("Origin");
  o.toLowerCase();
  String h = s_web.hostHeader();
  h.toLowerCase();
  return o == "http://" + h;
}

// True if this request may see and change settings; otherwise it has already been answered.
static bool allowed() {
  if (!host_ok()) {
    if (via_ap()) {  // captive portal: a phone asking some other host goes to the page
      s_web.sendHeader("Location", "http://" AP_IP_STR "/", true);
      s_web.send(302, "text/plain", "");
    } else {
      s_web.send(400, "text/plain", "bad host");
    }
    return false;
  }
  if (s_web.method() == HTTP_POST && !origin_ok()) {
    s_web.send(403, "text/plain", "cross-site request refused");
    return false;
  }
  if (via_ap()) return true;  // joining the setup network needs the password shown on the screen
  if (s_setup_mode) return true;
  if (settings().admin_pass[0]) {
    if (s_web.authenticate("admin", settings().admin_pass)) return true;
    s_web.requestAuthentication(BASIC_AUTH, "HomeBot", "Admin password");
    return false;
  }
  if (!has_secrets()) return true;  // fresh board: nothing to protect yet
  s_web.send(403, "text/html",
             "<!doctype html><meta name=viewport content='width=device-width'><body style='font:16px system-ui;"
             "background:#0b0a10;color:#eee;padding:24px'><h2>Locked</h2><p>Hold the BOOT key on the board for 5 "
             "seconds to open setup for 10 minutes, or set an admin password there.</p>");
  return false;
}

// ---------- pages ----------

static String esc(const char *s) {
  String o;
  for (; *s; s++) {
    switch (*s) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      case '\'': o += "&#39;"; break;
      default: o += *s;
    }
  }
  return o;
}

static const char PAGE_HEAD[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1"><title>HomeBot setup</title><style>
body{font:15px/1.45 system-ui,sans-serif;background:#0b0a10;color:#ece8e3;margin:0;padding:20px;max-width:560px}
h1{font-size:22px;margin:0 0 4px}h2{font-size:15px;color:#f5b971;margin:22px 0 6px;text-transform:uppercase;letter-spacing:.06em}
label{display:block;margin:10px 0 3px;color:#b9b3ad;font-size:13px}
input,select{width:100%;box-sizing:border-box;padding:10px;border-radius:10px;border:1px solid #333;background:#16141c;color:#fff;font:inherit}
.row{display:flex;gap:10px}.row>div{flex:1}.muted{color:#8a847e;font-size:13px}
button{margin-top:18px;width:100%;padding:13px;border:0;border-radius:12px;background:#f5b971;color:#1a1208;font:600 16px system-ui;cursor:pointer}
button.alt{background:#26232e;color:#ece8e3}a{color:#8fd3ff}.card{background:#14121a;border-radius:14px;padding:12px 14px;margin-top:12px}
</style></head><body>)HTML";

static void page_root() {
  if (!allowed()) return;
  const HbSettings &s = settings();
  String h = FPSTR(PAGE_HEAD);
  h += F("<h1>HomeBot Desk Companion</h1><div class=muted>Firmware " HB_FW_VERSION);
  if (WiFi.status() == WL_CONNECTED) h += " &middot; " + WiFi.localIP().toString() + " &middot; " + String(WiFi.RSSI()) + " dBm";
  if (settings_demo()) h += F(" &middot; demo mode");
  h += F("</div><form method=post action=/save>");
  h += F("<h2>Wi-Fi</h2><label>Network (2.4 GHz)</label><input name=ssid list=nets autocomplete=off value=\"");
  h += esc(s.wifi_ssid);
  h += F("\"><datalist id=nets></datalist><label>Password</label><input name=pass type=password placeholder=\"");
  h += s.wifi_pass[0] ? F("saved, leave empty to keep") : F("");
  h += F("\">");
  h += F("<h2>HomeBot server</h2><div class=muted>Lights, plugs, sensors and Spotify come from a "
         "<a href='https://github.com/Kanakjr/homebot-desk-companion#homebot-server'>HomeBot</a> API. Leave empty for demo data.</div>"
         "<div class=row><div><label>Host</label><input name=hb_host placeholder=homebot.local value=\"");
  h += esc(s.hb_host);
  h += F("\"></div><div style='flex:.4'><label>Port</label><input name=hb_port inputmode=numeric value=\"");
  h += String(s.hb_port);
  h += F("\"></div></div><label>API key</label><input name=hb_key type=password autocomplete=off placeholder=\"");
  h += s.hb_key[0] ? F("saved, leave empty to keep") : F("X-API-Key");
  h += F("\">");
  h += F("<h2>Mac companion</h2><div class=muted>Music themes, movie mode, Mac stats and your coding agents. "
         "Host empty = same as HomeBot, then Bonjour.</div><div class=row><div><label>Host</label><input name=c_host value=\"");
  h += esc(s.comp_host);
  h += F("\"></div><div style='flex:.4'><label>Port</label><input name=c_port inputmode=numeric value=\"");
  h += String(s.comp_port);
  h += F("\"></div></div><label>Board token</label><input name=c_token type=password autocomplete=off placeholder=\"");
  h += s.comp_token[0] ? F("saved, leave empty to keep") : F("COMPANION_BOARD_TOKEN");
  h += F("\">");
  h += F("<h2>This board</h2><label>Time zone (POSIX)</label><input name=tz list=tzs value=\"");
  h += esc(s.tz);
  h += F("\"><datalist id=tzs><option value='UTC0'><option value='IST-5:30'><option value='GMT0BST,M3.5.0/1,M10.5.0'>"
         "<option value='CET-1CEST,M3.5.0,M10.5.0/3'><option value='EST5EDT,M3.2.0,M11.1.0'><option value='PST8PDT,M3.2.0,M11.1.0'>"
         "<option value='JST-9'><option value='AEST-10AEDT,M10.1.0,M4.1.0/3'></datalist>"
         "<label>Never switch these (comma separated entity ids, power shown only)</label><input name=metered value=\"");
  h += esc(s.metered);
  h += F("\"><label>Admin password (settings page and OTA updates on your network)</label>"
         "<input name=admin type=password autocomplete=new-password placeholder=\"");
  h += s.admin_pass[0] ? F("saved, leave empty to keep") : F("not set: page locks once a key or token is saved");
  h += F("\"><button>Save and restart</button></form>"
         "<div class=card><b>Firmware</b><div class=muted>Upload a .bin built with <code>make build</code> "
         "(build/homebot-bot.ino.bin) or from the releases page.</div>"
         "<form method=post action=/update enctype=multipart/form-data><input type=file name=fw accept=.bin>"
         "<button class=alt>Update firmware</button></form></div>"
         "<form method=post action=/reset onsubmit=\"return confirm('Erase all saved settings?')\">"
         "<button class=alt>Erase settings</button></form>"
         "<script>fetch('/scan').then(r=>r.json()).then(l=>{const d=document.getElementById('nets');"
         "l.forEach(n=>{const o=document.createElement('option');o.value=n;d.appendChild(o)})}).catch(()=>{})</script>"
         "</body></html>");
  s_web.send(200, "text/html", h);
}

static void copy_arg(const char *name, char *dst, size_t n, bool secret) {
  if (!s_web.hasArg(name)) return;
  String v = s_web.arg(name);
  v.trim();
  if (secret && !v.length()) return;  // write-only: empty keeps the saved value
  strlcpy(dst, v.c_str(), n);
}

static void schedule_restart() {
  s_restart_pending = true;
  s_restart_at = millis() + 1200;
}

static void page_save() {
  if (!allowed()) return;
  const HbSettings old = settings();
  HbSettings s = old;
  copy_arg("ssid", s.wifi_ssid, sizeof s.wifi_ssid, false);
  copy_arg("pass", s.wifi_pass, sizeof s.wifi_pass, true);
  copy_arg("hb_host", s.hb_host, sizeof s.hb_host, false);
  copy_arg("hb_key", s.hb_key, sizeof s.hb_key, true);
  copy_arg("c_host", s.comp_host, sizeof s.comp_host, false);
  copy_arg("c_token", s.comp_token, sizeof s.comp_token, true);
  copy_arg("tz", s.tz, sizeof s.tz, false);
  copy_arg("metered", s.metered, sizeof s.metered, false);
  copy_arg("admin", s.admin_pass, sizeof s.admin_pass, true);
  if (s_web.hasArg("hb_port")) s.hb_port = (uint16_t)constrain(s_web.arg("hb_port").toInt(), 1, 65535);
  if (s_web.hasArg("c_port")) s.comp_port = (uint16_t)constrain(s_web.arg("c_port").toInt(), 1, 65535);
  if (!s.tz[0]) strlcpy(s.tz, "UTC0", sizeof s.tz);
  // A saved secret never follows a changed destination: new host or network with the field left
  // empty clears it, so nobody can point the board at their own server and receive the old key.
  auto blank = [](const char *n) { return !s_web.hasArg(n) || !s_web.arg(n).length(); };
  if (strcmp(s.wifi_ssid, old.wifi_ssid) && blank("pass")) s.wifi_pass[0] = 0;
  const bool hb_moved = strcmp(s.hb_host, old.hb_host) || s.hb_port != old.hb_port;
  if (hb_moved && blank("hb_key")) s.hb_key[0] = 0;
  const char *oc = old.comp_host[0] ? old.comp_host : old.hb_host;
  const char *nc = s.comp_host[0] ? s.comp_host : s.hb_host;
  if ((strcmp(oc, nc) || s.comp_port != old.comp_port) && blank("c_token")) s.comp_token[0] = 0;
  settings_save(s);
  Serial.println("[setup] settings saved, restarting");
  String h = FPSTR(PAGE_HEAD);
  h += F("<h1>Saved</h1><p>The board restarts now and joins your network. On the same network it is at "
         "<a href='http://homebot-bot.local'>homebot-bot.local</a>.</p></body></html>");
  s_web.send(200, "text/html", h);
  schedule_restart();
}

static void page_reset() {
  if (!allowed()) return;
  settings_reset();
  s_web.send(200, "text/html", String(FPSTR(PAGE_HEAD)) + F("<h1>Erased</h1><p>Restarting with defaults.</p>"));
  schedule_restart();
}

static void page_scan() {
  if (!allowed()) return;
  int n = WiFi.scanNetworks();
  String j = "[";
  for (int i = 0, k = 0; i < n; i++) {
    String ss = WiFi.SSID(i);
    if (!ss.length() || j.indexOf("\"" + ss + "\"") >= 0) continue;
    ss.replace("\\", "\\\\");
    ss.replace("\"", "\\\"");
    j += (k++ ? ",\"" : "\"") + ss + "\"";
  }
  j += "]";
  WiFi.scanDelete();
  s_web.send(200, "application/json", j);
}

static bool s_upload_ok;
static void page_update_done() {
  if (!allowed()) return;
  const bool ok = s_upload_ok && !Update.hasError();
  s_web.send(ok ? 200 : 500, "text/html",
             String(FPSTR(PAGE_HEAD)) + (ok ? F("<h1>Updated</h1><p>Restarting into the new firmware.</p>")
                                            : F("<h1>Update failed</h1><p>The board kept its current firmware.</p>")));
  if (ok) schedule_restart();
}

static void page_update_upload() {
  HTTPUpload &u = s_web.upload();
  if (u.status == UPLOAD_FILE_START) {
    s_upload_ok = false;
    // Same rule as the pages, checked without answering (the answer comes in page_update_done).
    const bool ok = host_ok() && origin_ok() &&
                    (via_ap() || s_setup_mode ||
                     (settings().admin_pass[0] ? s_web.authenticate("admin", settings().admin_pass) : !has_secrets()));
    if (!ok) return;
    Serial.printf("[setup] firmware upload %s\n", u.filename.c_str());
    s_upload_ok = Update.begin(UPDATE_SIZE_UNKNOWN);
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (s_upload_ok && Update.write(u.buf, u.currentSize) != u.currentSize) s_upload_ok = false;
  } else if (u.status == UPLOAD_FILE_END) {
    if (s_upload_ok) s_upload_ok = Update.end(true);
    Serial.printf("[setup] firmware upload %s (%u bytes)\n", s_upload_ok ? "ok" : "failed", (unsigned)u.totalSize);
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    s_upload_ok = false;
  }
}

static void page_not_found() {
  // Captive portal: phones probe a known URL on joining; send everything on the setup network to the page.
  if (via_ap() && s_web.hostHeader() != AP_IP_STR) {
    s_web.sendHeader("Location", "http://" AP_IP_STR "/", true);
    s_web.send(302, "text/plain", "");
    return;
  }
  s_web.send(404, "text/plain", "not found");
}

static void web_start() {
  if (s_web_on) return;
  s_web.on("/", HTTP_GET, page_root);
  s_web.on("/save", HTTP_POST, page_save);
  s_web.on("/reset", HTTP_POST, page_reset);
  s_web.on("/scan", HTTP_GET, page_scan);
  s_web.on("/update", HTTP_POST, page_update_done, page_update_upload);
  s_web.onNotFound(page_not_found);
  static const char *HDRS[] = {"Origin"};
  s_web.collectHeaders(HDRS, 1);  // WebServer keeps only headers asked for before begin()
  s_web.begin();
  s_web_on = true;
  Serial.println("[setup] settings page on port 80");
}

// ---------- setup network ----------

static void on_later() { s_close_req = true; }

static void ap_start(bool user) {
  if (!s_ap) {
    uint8_t mac[6];
    WiFi.macAddress(mac);
    snprintf(s_ap_ssid, sizeof s_ap_ssid, "HomeBot-Setup-%02X%02X", mac[4], mac[5]);
    snprintf(s_ap_pass, sizeof s_ap_pass, "%08lu", (unsigned long)(esp_random() % 100000000UL));
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
    WiFi.softAP(s_ap_ssid, s_ap_pass);
    s_dns.setErrorReplyCode(DNSReplyCode::NoError);
    s_dns.start(53, "*", WiFi.softAPIP());
    s_ap = true;
    Serial.printf("[setup] setup network %s up (%s)\n", s_ap_ssid, user ? "BOOT held" : "no Wi-Fi");
  }
  if (user) {
    s_setup_mode = true;
    s_setup_until = millis() + SETUP_WINDOW_MS;
  }
  web_start();
  UI_CALL({
    setup_screen_set_on_close(on_later);
    setup_screen_show(s_ap_ssid, s_ap_pass, "http://" AP_IP_STR);
  });
}

static void ap_stop() {
  if (!s_ap) return;
  s_dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  s_ap = false;
  s_setup_mode = false;
  UI_CALL(setup_screen_hide());
  Serial.println("[setup] setup network closed");
}

// ---------- OTA ----------

static void ota_start() {
  if (s_ota_on || !settings().admin_pass[0]) return;  // never an open OTA port: the repo is public
  ArduinoOTA.setHostname("homebot-bot");
  ArduinoOTA.setPassword(settings().admin_pass);
  ArduinoOTA.setMdnsEnabled(false);  // we own mDNS (the companion link shares it)
  ArduinoOTA.onStart([] { Serial.println("[ota] update starting"); });
  ArduinoOTA.onError([](ota_error_t e) { Serial.printf("[ota] error %d\n", (int)e); });
  ArduinoOTA.begin();
  if (provision_mdns()) MDNS.enableArduino(3232, true);
  s_ota_on = true;
  Serial.println("[ota] ready (password protected)");
}

// ---------- Improv Serial (https://www.improv-wifi.com/serial/) ----------

enum : uint8_t { IMP_STATE = 1, IMP_ERROR = 2, IMP_RPC = 3, IMP_RESULT = 4 };
enum : uint8_t { ST_READY = 2, ST_PROVISIONING = 3, ST_PROVISIONED = 4 };
enum : uint8_t { CMD_WIFI = 1, CMD_STATE = 2, CMD_INFO = 3, CMD_SCAN = 4 };

static void imp_send(uint8_t type, const uint8_t *data, uint8_t len) {
  uint8_t pkt[10 + 255];
  memcpy(pkt, "IMPROV", 6);
  pkt[6] = 1, pkt[7] = type, pkt[8] = len;
  memcpy(pkt + 9, data, len);
  uint8_t cs = 0;
  for (int i = 0; i < 9 + len; i++) cs += pkt[i];
  pkt[9 + len] = cs;
  Serial.write(pkt, 10 + len);
  Serial.write('\n');
}

static void imp_byte(uint8_t type, uint8_t v) { imp_send(type, &v, 1); }

static void imp_result(uint8_t cmd, const char *const *strs, int n) {
  uint8_t d[255];
  int k = 2;
  for (int i = 0; i < n; i++) {
    const int l = strlen(strs[i]);
    if (k + 1 + l > 255) break;
    d[k++] = l;
    memcpy(d + k, strs[i], l);
    k += l;
  }
  d[0] = cmd, d[1] = k - 2;
  imp_send(IMP_RESULT, d, k);
}

static String url_now() { return "http://" + WiFi.localIP().toString() + "/"; }

static void imp_rpc(const uint8_t *d, uint8_t len) {
  if (len < 2) return imp_byte(IMP_ERROR, 1);
  const uint8_t cmd = d[0];
  if (cmd == CMD_INFO) {
    const char *info[] = {"HomeBot Desk Companion", HB_FW_VERSION, "ESP32-S3", "homebot-bot"};
    imp_result(CMD_INFO, info, 4);
  } else if (cmd == CMD_STATE) {
    if (WiFi.status() == WL_CONNECTED) {
      imp_byte(IMP_STATE, ST_PROVISIONED);
      String u = url_now();
      const char *r[] = {u.c_str()};
      imp_result(CMD_STATE, r, 1);
    } else {
      imp_byte(IMP_STATE, ST_READY);
    }
  } else if (cmd == CMD_SCAN) {
    int n = WiFi.scanNetworks();
    for (int i = 0; i < n; i++) {
      String ss = WiFi.SSID(i), rssi = String(WiFi.RSSI(i));
      if (!ss.length()) continue;
      const char *r[] = {ss.c_str(), rssi.c_str(), WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "NO" : "YES"};
      imp_result(CMD_SCAN, r, 3);
    }
    WiFi.scanDelete();
    imp_result(CMD_SCAN, nullptr, 0);
  } else if (cmd == CMD_WIFI) {
    const uint8_t sl = d[2];
    if (3 + sl > len) return imp_byte(IMP_ERROR, 1);
    const uint8_t pl = d[3 + sl];
    if (4 + sl + pl > len || sl > 32 || pl > 64) return imp_byte(IMP_ERROR, 1);
    char ssid[33] = {0}, pass[65] = {0};
    memcpy(ssid, d + 3, sl);
    memcpy(pass, d + 4 + sl, pl);
    imp_byte(IMP_STATE, ST_PROVISIONING);
    Serial.printf("[setup] Improv: joining %s\n", ssid);
    WiFi.mode(s_ap ? WIFI_AP_STA : WIFI_STA);
    WiFi.begin(ssid, pass);
    for (int i = 0; i < 75 && WiFi.status() != WL_CONNECTED; i++) vTaskDelay(pdMS_TO_TICKS(200));
    if (WiFi.status() != WL_CONNECTED) {
      imp_byte(IMP_ERROR, 3);  // unable to connect
      imp_byte(IMP_STATE, ST_READY);
      return;
    }
    HbSettings s = settings();  // saved only once it worked
    strlcpy(s.wifi_ssid, ssid, sizeof s.wifi_ssid);
    strlcpy(s.wifi_pass, pass, sizeof s.wifi_pass);
    settings_save(s);
    imp_byte(IMP_ERROR, 0);
    imp_byte(IMP_STATE, ST_PROVISIONED);
    String u = url_now();
    const char *r[] = {u.c_str()};
    imp_result(CMD_WIFI, r, 1);
  } else {
    imp_byte(IMP_ERROR, 2);  // unknown command
  }
}

static void serial_line(char *line) {
  if (!strncmp(line, "imu", 3)) imu_stream_cmd(line);
  else if (!strcmp(line, "setup")) s_setup_req = true;
  else if (!strcmp(line, "reboot")) schedule_restart();
}

static void serial_poll() {
  static uint8_t buf[300];
  static size_t n = 0;
  static int need = -1;  // bytes still missing for an Improv packet, -1 = text mode
  while (Serial.available() > 0) {
    const int c = Serial.read();
    if (c < 0) break;
    if (n >= sizeof buf) n = 0, need = -1;
    buf[n++] = (uint8_t)c;
    if (need < 0) {
      if (n >= 6 && !memcmp(buf + n - 6, "IMPROV", 6)) {
        memmove(buf, buf + n - 6, 6);
        n = 6;
        need = 3;  // version, type, length
      } else if (c == '\n' || c == '\r') {
        buf[n - 1] = 0;
        if (n > 1) serial_line((char *)buf);
        n = 0;
      }
      continue;
    }
    if (--need > 0) continue;
    if (n == 9) {
      need = buf[8] + 1;  // data + checksum
      continue;
    }
    // Full packet: check and dispatch.
    uint8_t cs = 0;
    for (size_t i = 0; i < n - 1; i++) cs += buf[i];
    if (cs == buf[n - 1] && buf[6] == 1 && buf[7] == IMP_RPC) imp_rpc(buf + 9, buf[8]);
    n = 0, need = -1;
  }
}

// ---------- task ----------

static void provision_task(void *) {
  for (;;) {
    serial_poll();
    const uint32_t now = millis();
    const bool sta = WiFi.status() == WL_CONNECTED;
    if (sta && !s_sta_up) {
      s_sta_up = true, s_ever_connected = true, s_sta_up_at = now;
      configTzTime(settings().tz, "pool.ntp.org", "time.google.com");
      provision_mdns();
      web_start();
      ota_start();
      if (s_ap) UI_CALL(setup_screen_set_url(("http://" + WiFi.localIP().toString()).c_str()));
    } else if (!sta && s_sta_up) {
      s_sta_up = false;
    }
    if (s_setup_req) {
      s_setup_req = false;
      ap_start(true);
    }
    if (s_close_req) {  // "Later": a user-opened window closes; an automatic one keeps running quietly
      s_close_req = false;
      if (s_setup_mode) ap_stop();
    }
    if (!s_ap && !s_ever_connected &&
        ((!settings_has_wifi() && now > AUTO_AP_NO_WIFI_MS) || (settings_has_wifi() && now > AUTO_AP_LOST_MS)))
      ap_start(false);
    if (s_ap) {
      s_dns.processNextRequest();
      if (s_setup_mode && (int32_t)(now - s_setup_until) > 0) ap_stop();
      else if (!s_setup_mode && sta && now - s_sta_up_at > AUTO_AP_LINGER_MS) ap_stop();
    }
    if (s_web_on) s_web.handleClient();
    if (s_ota_on) ArduinoOTA.handle();
    if (s_restart_pending && (int32_t)(now - s_restart_at) > 0) ESP.restart();
    vTaskDelay(pdMS_TO_TICKS(s_ap || s_web_on ? 5 : 20));
  }
}

void provision_begin() {
  s_mdns_mx = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(provision_task, "provision", 8 * 1024, nullptr, 1, nullptr, 0);
}

bool provision_ap_active() { return s_ap; }
void provision_on_wifi() {}  // the task notices the station on its own; kept as a hook for the net task
void provision_request_setup() { s_setup_req = true; }
