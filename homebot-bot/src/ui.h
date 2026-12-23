// Round 466x466 UI for HomeBot Bot (LVGL 8): Pumpkin is the home screen.
// Every ui_* function must be called with the LVGL lock held.
#pragma once
#include <lvgl.h>
#include "homebot_api.h"
#include "companion_types.h"
#include "ctx_types.h"
#include "tile_types.h"

void ui_init();

// Callbacks from the background tasks (lock held by caller).
void ui_on_status(const char *text, bool online);
void ui_on_snapshot(const HbSnapshot &snap);
void ui_on_actions(const HbAction *actions, int count);
void ui_on_chat_reply(const char *text, bool ok);
void ui_on_control_done(const char *entity_id, bool ok);
void ui_on_action_done(const char *action_id, bool ok);
void ui_on_sys(const MacStats &m);  // Mac health from the companion link
void ui_on_context(const ContextState &ctx);
void ui_on_agents(const AgentsState &ag);
void ui_on_event(const PopinEvent &ev);
void ui_on_voice(const char *state);  // the Mac's voice assistant: wake | listening | thinking | speaking | idle
void ui_on_tiles_meta(int count);
void ui_on_theme(uint32_t accent, uint32_t accent2, bool set);  // album-art accent for Music (set=false: default)
void ui_on_tile(const TileData &tile);

// True while the screen is on (the network task only polls then). Lock-free.
bool ui_is_awake();

// Screens: Watch OS layout (Crew up, Music left, Home controls down, Tile Carousel right).
// UI_CLOCK is retired (the scene action wheel); the slot stays so screen numbers in tools and logs
// don't shift. UI_CONTROLS is the Home controls stack (swipe down from home). UI_COLOR (the old
// Room slot) is the Lights colour app, opened from a light card.
enum UiScreen { UI_HOME, UI_COLOR, UI_MUSIC, UI_MAC, UI_CLOCK, UI_CREW, UI_CONTROLS, UI_TILES, UI_SCREEN_COUNT };

// Benchmark / simulator helpers (lock held by caller).
void ui_bench_goto(int screen);      // animated, like a swipe
void ui_bench_goto_now(int screen);  // no animation
lv_obj_t *ui_bench_tile(int screen); // the screen's container
int ui_current_screen();             // the UiScreen on display (simulator / tests)
int ui_crew_view();  // 0 list, 1 one session, 2 today (Crew screen)
void ui_controls_goto(int page);     // Home controls stack: jump to a card
int ui_controls_page();
int ui_controls_count();
// A confirmed double flick (flick.h); the emulator calls it for "shake left" and so on.
void ui_flick(int dir);
// Emulator: force night on (1) / off (0) / back to the clock (-1).
void ui_set_night_override(int v);

// Cinema lights scene: dim every light that is on to 20%; the next call puts each back as it was.
// Lights only (plugs and metered devices are never touched).
enum { UI_SCENE_NONE = 0, UI_SCENE_DIMMED = 1, UI_SCENE_RESTORED = 2 };
int ui_dim_scene_toggle();
void ui_dim_scene_restore();
