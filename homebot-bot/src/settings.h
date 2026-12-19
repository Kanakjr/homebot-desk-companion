// Runtime settings: what secrets.h used to be the only source of.
// Defaults come from secrets.h / config.h (so an existing build keeps working with nothing to set up);
// anything saved from the setup portal, the settings page or Improv (NVS namespace "homebot") wins.
// A board flashed from the web flasher has no secrets.h: it starts in demo mode and opens setup.
#pragma once
#include <stdint.h>
#include <stddef.h>

struct HbSettings {
  char wifi_ssid[33];
  char wifi_pass[65];
  char hb_host[64];       // HomeBot API host (empty = no HomeBot: demo data)
  uint16_t hb_port;
  char hb_key[80];        // X-API-Key
  char comp_host[64];     // companion host (empty = same as hb_host, then Bonjour)
  uint16_t comp_port;
  char comp_token[80];    // companion board token (empty = movie mode / crew off)
  char tz[48];            // POSIX TZ, e.g. "IST-5:30", "CET-1CEST,M3.5.0,M10.5.0/3"
  char metered[160];      // comma separated entity ids that are shown but never switched
  char admin_pass[33];    // settings page + OTA password (empty = both off on the LAN)
};

void settings_begin();                        // load defaults, then NVS
const HbSettings &settings();
bool settings_save(const HbSettings &s);      // write all to NVS (and the live copy)
void settings_reset();                        // erase NVS: back to compiled defaults

bool settings_has_wifi();                     // any network to try (NVS or compiled)
bool settings_has_homebot();                  // a real HomeBot host + key (not the template placeholders)
// Demo mode: nothing configured at all, so the board shows sample data instead of an empty UI.
// Deliberately NOT "HomeBot unreachable": a server restart must never put fake lights on a real desk.
bool settings_demo();
const char *settings_companion_host();        // comp_host, else hb_host

// True for template values ("REPLACE_ME", "your-2.4GHz-ssid", ...).
bool settings_placeholder(const char *v);
