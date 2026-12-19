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
void ui_on_tiles_meta(int count);
void ui_on_tile(const TileData &tile);

// True while the screen is on (the network task only polls then). Lock-free.
bool ui_is_awake();

// Screens: Watch OS layout (fixed Crew/Music/Pet + dynamic right Tile Carousel).
enum UiScreen { UI_HOME, UI_LIGHTS, UI_MUSIC, UI_MAC, UI_CLOCK, UI_CREW, UI_PET, UI_TILES, UI_SCREEN_COUNT };

// Benchmark / simulator helpers (lock held by caller).
void ui_bench_goto(int screen);      // animated, like a swipe
void ui_bench_goto_now(int screen);  // no animation
lv_obj_t *ui_bench_tile(int screen); // the screen's container
void ui_debug_wheel(int hover);      // open the scene wheel with a segment hovered (-1 none, -2 close)
