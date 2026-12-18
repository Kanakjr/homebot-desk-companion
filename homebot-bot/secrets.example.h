// Template for secrets.h. Copy to secrets.h (git-ignored) and fill in,
// or run `make secrets` to copy it and pull the API key from HomeBot's .env.
#pragma once

#ifndef WIFI_CREDENTIAL_TYPE_DEFINED
#define WIFI_CREDENTIAL_TYPE_DEFINED
struct WifiCredential {
  const char *ssid;
  const char *pass;
};
#endif

// Wi-Fi: the ESP32-S3 joins 2.4 GHz networks only.
// Add all known networks here (e.g. home router, phone hotspot).
// The bot connects to whichever is in range with the strongest signal.
static const WifiCredential WIFI_NETWORKS[] __attribute__((unused)) = {
  { "your-2.4GHz-ssid", "your-wifi-password" },
  // { "phone-hotspot-ssid", "hotspot-password" },
};
#define WIFI_NETWORKS_COUNT (sizeof(WIFI_NETWORKS) / sizeof(WIFI_NETWORKS[0]))

// Legacy fallback macros
#define WIFI_SSID "your-2.4GHz-ssid"
#define WIFI_PASS "your-wifi-password"

// HomeBot core API on the Mac mini (FastAPI, port 8321).
// This is a DHCP address on the LAN; reserve it in the router or update it here if it changes.
#define HOMEBOT_HOST "192.168.68.100"
#define HOMEBOT_PORT 8321

// Value of HOMEBOT_API_KEY from ~/HomeServer/Apps/homebot/.env (sent as X-API-Key).
#define HOMEBOT_API_KEY "REPLACE_ME"

// Movie mode: COMPANION_BOARD_TOKEN from ~/HomeServer/Apps/homebot-companion/.env (`make secrets`
// copies it). The companion runs on the HomeBot Mac; the board finds it at HOMEBOT_HOST, or by
// Bonjour if that fails. Leave the token empty to switch movie mode off.
#define COMPANION_TOKEN "REPLACE_COMPANION"
// #define COMPANION_HOST "192.168.68.100"
// #define COMPANION_PORT 8345
