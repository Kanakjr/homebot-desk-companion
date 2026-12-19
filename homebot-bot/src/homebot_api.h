// HomeBot REST client.
//
// Two background tasks so nothing ever blocks the UI or each other:
//   homebot_net : device control (front of queue) + state polling
//   homebot_ai  : chat and skill runs, which go through the local LLM and can take ~60 s
// Results come back through ui_* callbacks, which are invoked with the LVGL lock held.
#pragma once
#include <Arduino.h>
#include "config.h"

enum class EntityKind : uint8_t { Light, Switch, Fan };

struct HbEntity {
  char id[48];
  char name[32];
  EntityKind kind;
  bool on;
  int brightness;  // lights: 1..bmax as reported by HomeBot, -1 if unknown
  int bmax;        // brightness scale: Tapo bulbs use 1-100, WiZ uses 1-255
  float power;     // plugs: watts, NAN if unknown
  char mode[12];   // purifier: auto / silent / favorite
  uint8_t caps;    // lights: HB_CAP_TEMP (white temperature), HB_CAP_RGB (colour)
  int kelvin;      // lights: current white temperature, -1 unknown / in colour mode
};
#define HB_CAP_TEMP 1
#define HB_CAP_RGB 2

// True for a metered-only entity (HB_METERED_ONLY in config.h): show it, never switch it.
bool hb_metered_only(const HbEntity &e);
bool hb_metered_only_id(const char *id);

// A one-tap "action": a saved scene or an active HomeBot skill.
struct HbAction {
  char id[48];
  char name[32];
  bool is_scene;
};

// Spotify / Alexa players.
struct HbMedia {
  char id[48];
  char name[32];
  char state[12];   // playing / paused / idle
  char title[48];
  char artist[40];
  float volume;     // 0..1, NAN if unknown
};

struct HbSnapshot {
  HbEntity entities[HB_MAX_ENTITIES];
  int entity_count = 0;
  HbMedia media[HB_MAX_MEDIA];
  int media_count = 0;
  float temperature = NAN;
  float humidity = NAN;
  int pm25 = -1;
  // 3D printer (Bambu via HomeBot)
  char printer_status[16] = "";
  float printer_progress = 0;   // %
  int printer_remaining = 0;    // minutes
  float nozzle_temp = NAN, bed_temp = NAN;
  // Network (Deco)
  int net_clients = -1;
  float net_down = NAN, net_up = NAN;  // KB/s
  // Contact / motion
  bool door_open = false;
  bool door_known = false;
};

// Start Wi-Fi and the background tasks.
void hb_begin();

// Device control. These return immediately; the UI should update optimistically.
// They send an explicit target state (never a blind toggle), so a stale UI can't
// flip a device the wrong way.
void hb_set_power(const HbEntity &e, bool on);
void hb_set_light(const char *entity_id, int brightness);  // device scale (1..bmax), 0 = off
void hb_set_fan_mode(const char *entity_id, const char *mode);
// Light colour: kelvin > 0 = white at that temperature, else rgb (0xRRGGBB). Turns the light on.
void hb_set_color(const char *entity_id, int kelvin, uint32_t rgb);
// Media: action is play / pause / next / previous / volume_set (volume 0..1).
void hb_media(const char *entity_id, const char *action, float volume = NAN);

void hb_refresh();
void hb_load_actions();
void hb_run_action(const HbAction &action);
bool hb_chat(const char *message);  // false if a chat is already in flight

bool hb_wifi_connected();
