// Press-and-hold to confirm, for taps that change the house or the Mac (scenes, Mac macros).
//
// On a 36 mm screen that gets brushed while reaching across the desk, a single tap must not run
// "Good Night" or lock the Mac. A dial calls hold_confirm_press() when a finger lands on one of
// its actions: a ring fills in the middle of the screen (where the finger isn't) with the
// action's name, and the action runs only if the finger stays put for HOLD_CONFIRM_MS. Letting go
// early shows a "Hold to run ..." hint; sliding away or swiping cancels silently.
//
// Feed it the dial object's events with hold_confirm_event() (LV_EVENT_ALL). Needs the LVGL lock.
#pragma once
#include <lvgl.h>
#include <stdint.h>

#define HOLD_CONFIRM_MS 600   // long enough to be deliberate, short enough not to feel slow
#define HOLD_SLOP_PX 28       // the finger may roll this far while holding

typedef void (*hold_fire_fn)(int arg);

// Start a hold at point p for an action (label shown in the ring, e.g. "MOVIE").
void hold_confirm_press(lv_point_t p, uint32_t color, const char *label, hold_fire_fn fire, int arg);
// Forward PRESSING / RELEASED / PRESS_LOST of the dial that started the hold.
void hold_confirm_event(lv_event_t *e);
void hold_confirm_cancel();
bool hold_confirm_active();
// Where "Hold to run MOVIE" goes when the finger lets go too early (the UI's toast).
void hold_confirm_set_hint(void (*hint)(const char *text));
