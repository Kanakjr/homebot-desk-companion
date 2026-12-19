// Runtime settings. See settings.h. Arduino-free apart from the NVS calls, so the simulators link it too.
#include "settings.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "config.h"

#ifdef ARDUINO
#include <Preferences.h>
#endif

#ifndef HOMEBOT_HOST
#define HOMEBOT_HOST ""
#endif
#ifndef HOMEBOT_PORT
#define HOMEBOT_PORT 8321
#endif
#ifndef HOMEBOT_API_KEY
#define HOMEBOT_API_KEY ""
#endif
#ifndef COMPANION_TOKEN
#define COMPANION_TOKEN ""
#endif
#ifndef COMPANION_HOST
#define COMPANION_HOST ""
#endif
#ifndef COMPANION_PORT
#define COMPANION_PORT 8345
#endif
#ifndef HB_OTA_PASS
#define HB_OTA_PASS ""
#endif

static HbSettings s_set;
static bool s_loaded;

bool settings_placeholder(const char *v) {
  if (!v || !*v) return true;
  static const char *const PH[] = {"REPLACE_ME", "REPLACE_COMPANION", "your-2.4GHz-ssid", "your-wifi-password"};
  for (const char *p : PH)
    if (!strcmp(v, p)) return true;
  return false;
}

static void put(char *dst, size_t n, const char *src) {
  if (!src || settings_placeholder(src)) src = "";
  strncpy(dst, src, n - 1);
  dst[n - 1] = 0;
}

static void load_defaults(HbSettings &s) {
  memset(&s, 0, sizeof s);
#if HB_HAS_SECRETS && !defined(HB_PUBLIC_BUILD)
  // Only a real secrets.h counts: the template's example host must not look like a configured server.
  put(s.hb_host, sizeof s.hb_host, HOMEBOT_HOST);
  put(s.hb_key, sizeof s.hb_key, HOMEBOT_API_KEY);
  put(s.comp_token, sizeof s.comp_token, COMPANION_TOKEN);
  put(s.comp_host, sizeof s.comp_host, COMPANION_HOST);
  put(s.admin_pass, sizeof s.admin_pass, HB_OTA_PASS);
#endif
  s.hb_port = HOMEBOT_PORT;
  s.comp_port = COMPANION_PORT;
#ifdef HB_PUBLIC_BUILD
  put(s.tz, sizeof s.tz, "UTC0");  // config.h's zone and never-switch ids are the author's desk, not yours
  put(s.metered, sizeof s.metered, "");
#else
  put(s.tz, sizeof s.tz, HB_TZ);
  put(s.metered, sizeof s.metered, HB_METERED_ONLY);
#endif
}

#ifdef ARDUINO
static void get_str(Preferences &p, const char *key, char *dst, size_t n) {
  if (!p.isKey(key)) return;
  String v = p.getString(key, "");
  strncpy(dst, v.c_str(), n - 1);
  dst[n - 1] = 0;
}
#endif

void settings_begin() {
  s_loaded = true;
  load_defaults(s_set);
#ifdef ARDUINO
  Preferences p;
  if (!p.begin("homebot", true)) return;  // nothing saved yet
  get_str(p, "ssid", s_set.wifi_ssid, sizeof s_set.wifi_ssid);
  get_str(p, "pass", s_set.wifi_pass, sizeof s_set.wifi_pass);
  get_str(p, "hb_host", s_set.hb_host, sizeof s_set.hb_host);
  get_str(p, "hb_key", s_set.hb_key, sizeof s_set.hb_key);
  get_str(p, "c_host", s_set.comp_host, sizeof s_set.comp_host);
  get_str(p, "c_token", s_set.comp_token, sizeof s_set.comp_token);
  get_str(p, "tz", s_set.tz, sizeof s_set.tz);
  get_str(p, "metered", s_set.metered, sizeof s_set.metered);
  get_str(p, "admin", s_set.admin_pass, sizeof s_set.admin_pass);
  if (p.isKey("hb_port")) s_set.hb_port = p.getUShort("hb_port", s_set.hb_port);
  if (p.isKey("c_port")) s_set.comp_port = p.getUShort("c_port", s_set.comp_port);
  p.end();
#endif
}

// Loads on first use too: anything that asks before settings_begin() (or a simulator that never
// calls it) still gets the compiled defaults, e.g. the metered-only list.
const HbSettings &settings() {
  if (!s_loaded) settings_begin();
  return s_set;
}

bool settings_save(const HbSettings &s) {
  s_loaded = true;
  s_set = s;
#ifdef ARDUINO
  Preferences p;
  if (!p.begin("homebot", false)) return false;
  p.putString("ssid", s.wifi_ssid);
  p.putString("pass", s.wifi_pass);
  p.putString("hb_host", s.hb_host);
  p.putString("hb_key", s.hb_key);
  p.putString("c_host", s.comp_host);
  p.putString("c_token", s.comp_token);
  p.putString("tz", s.tz);
  p.putString("metered", s.metered);
  p.putString("admin", s.admin_pass);
  p.putUShort("hb_port", s.hb_port);
  p.putUShort("c_port", s.comp_port);
  p.end();
#endif
  return true;
}

void settings_reset() {
#ifdef ARDUINO
  Preferences p;
  if (p.begin("homebot", false)) {
    p.clear();
    p.end();
  }
#endif
  load_defaults(s_set);
}

bool settings_has_wifi() {
  if (settings().wifi_ssid[0]) return true;
#if !defined(HB_PUBLIC_BUILD)
  for (size_t i = 0; i < WIFI_NETWORKS_COUNT; i++)
    if (!settings_placeholder(WIFI_NETWORKS[i].ssid)) return true;
#endif
  return false;
}

bool settings_has_homebot() { return settings().hb_host[0] && settings().hb_key[0]; }

bool settings_demo() { return !settings_has_homebot() && !settings().comp_token[0]; }

const char *settings_companion_host() { return settings().comp_host[0] ? settings().comp_host : settings().hb_host; }
