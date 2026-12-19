#pragma once

#ifndef WIFI_CREDENTIAL_TYPE_DEFINED
#define WIFI_CREDENTIAL_TYPE_DEFINED
struct WifiCredential {
  const char *ssid;
  const char *pass;
};
#endif

// HB_PUBLIC_BUILD (make build PUBLIC=1, the web flasher image): never read secrets.h, even if one is
// on this machine. Everything comes from the setup page / Improv at runtime.
#if __has_include("../secrets.h") && !defined(HB_PUBLIC_BUILD)
#include "../secrets.h"
#define HB_HAS_SECRETS 1
#else
#ifndef HB_PUBLIC_BUILD
#warning "secrets.h not found: building with placeholder values from secrets.example.h (run `make secrets`)"
#endif
#include "../secrets.example.h"
#define HB_HAS_SECRETS 0
#endif

// Fallback if secrets.h only defined legacy WIFI_SSID / WIFI_PASS without WIFI_NETWORKS_COUNT
#ifndef WIFI_NETWORKS_COUNT
#ifdef WIFI_SSID
#ifndef WIFI_PASS
#define WIFI_PASS ""
#endif
static const WifiCredential WIFI_NETWORKS[] __attribute__((unused)) = {
  { WIFI_SSID, WIFI_PASS }
};
#define WIFI_NETWORKS_COUNT (sizeof(WIFI_NETWORKS) / sizeof(WIFI_NETWORKS[0]))
#else
static const WifiCredential WIFI_NETWORKS[] __attribute__((unused)) = {};
#define WIFI_NETWORKS_COUNT 0
#endif
#endif

// Firmware version: shown on the settings page, sent to Improv and the companion, matched by the web flasher.
#define HB_FW_VERSION "2.4.0"

// Session id for /api/chat so the bot's conversation stays separate from the dashboard's.
#define HB_CHAT_SESSION "homebot-bot"

// POSIX timezone for the clock (India Standard Time).
#define HB_TZ "IST-5:30"

#define HB_POLL_INTERVAL_MS   8000    // entity refresh while the screen is awake
#define HB_HTTP_TIMEOUT_MS    8000    // device control and polling
#define HB_CHAT_TIMEOUT_MS    60000   // local LLM can take a while (HTTPClient max is 65 s)
#define HB_SCREEN_DIM_MS      30000   // dim after inactivity
#define HB_SCREEN_OFF_MS      90000   // black (AMOLED: near-zero power) after inactivity
#define HB_FACE_DIM_MS        60000   // the Face page stays up longer (it's always moving, so no burn-in)
#define HB_FACE_OFF_MS        300000
// Always on: never dim or switch the screen off (also ignores face-down). Set to 0 for the
// battery-style dim/off timers above. While always on, an idle control page goes back to the
// Face after HB_FACE_RETURN_MS, so static UI isn't left burning into the AMOLED.
#ifndef HB_ALWAYS_ON
#define HB_ALWAYS_ON          1
#endif
// Even when always on, the panel sleeps at night (NIGHT_START..NIGHT_END in ui.cpp) after this long
// untouched, unless a film plays or an agent waits. Touch, BOOT or a lift wakes it. 0 = never.
#ifndef HB_NIGHT_SLEEP_MS
#define HB_NIGHT_SLEEP_MS     600000
#endif
#define HB_FACE_RETURN_MS     60000   // a static card (tiles, pet, idle music) goes home after this long untouched
// A "live" card (Music while something plays, Crew while an agent works or waits) stays up while it
// is showing something that changes, up to this long, then goes home anyway (AMOLED burn-in).
#define HB_LIVE_RETURN_MS     600000

// Metered-only devices: the board shows their power draw but NEVER switches them (the Mac mini
// and the desk run off these plugs; turning one off from a 36 mm screen is never what you want).
// Exact HomeBot entity ids (switches only), comma separated. Exact on purpose: a substring like
// "desk" would also catch a future "light.desk_lamp" and make it silently undimmable.
// Enforced twice: the UI draws them without a control, and hb_set_power refuses them.
#ifndef HB_METERED_ONLY
#define HB_METERED_ONLY "switch.workstation,switch.desk"
#endif

#define HB_MAX_ENTITIES 24
#define HB_MAX_ACTIONS  16
#define HB_MAX_MEDIA    6
