// Demo mode: sample home, music, Mac stats and agents for a board with nothing configured
// (a fresh web-flasher install). Controls change the sample state, so every screen is usable.
// Arduino-free: the simulators link it too.
#pragma once
#include <stdint.h>
#include "homebot_api.h"
#include "ctx_types.h"
#include "companion_types.h"

void demo_snapshot(HbSnapshot &out);       // current sample state (song position advances)
const HbAction *demo_actions(int *count);

// Controls: change the sample state. Return false if the id is unknown.
bool demo_power(const char *id, bool on);
bool demo_light(const char *id, int brightness);
bool demo_color(const char *id, int kelvin, uint32_t rgb);
bool demo_fan(const char *id, const char *mode);
bool demo_media(const char *id, const char *action, float volume);

// Companion-side samples. demo_agents cycles one agent working -> waiting -> done over ~2 minutes
// so the "needs you" alert shows itself; *popin is set (and returns true) when a pop-in is due.
MacStats demo_sys(uint32_t now_ms);
bool demo_agents(uint32_t now_ms, AgentsState &out, PopinEvent *popin);
