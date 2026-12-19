// Link to the HomeBot Companion service on the Mac (homebot-companion/ in this repo).
//
// One TCP connection, newline-delimited JSON (protocol in homebot-companion/companion.py).
// The board dials out: first to COMPANION_HOST (default: the HomeBot host, the same Mac),
// then to whatever Bonjour finds for _homebot-companion._tcp, and reconnects with backoff.
// Messages arrive on a background task and reach movie.cpp with the LVGL lock held.
#pragma once
#include <Arduino.h>

#include "companion_types.h"

void companion_begin();          // no-op without COMPANION_TOKEN in secrets.h
bool companion_connected();

// Player commands: a = toggle / play / pause / seek / seek_rel / vol / next.
void companion_cmd(const char *a, float v = NAN);
// Ambience preset: movie / pause / bright / off.
void companion_ambience(const char *preset);
// UI v2 board -> hub messages (read-only agent focus, card lock, pop-in dismissal).
void companion_focus_session(const char *session_id);
void companion_tile_action(const char *tile_id, const char *action_id);
void companion_lock(const char *face);  // nullptr unlocks
void companion_seen(const char *kind);
