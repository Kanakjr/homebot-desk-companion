// Wrist flicks from the IMU (Arduino-free, so the emulator runs the same detector).
//
// A flick is a quick jerk of the board along one screen axis and back. One jerk is easy to do by
// accident (picking the board up, bumping the desk), so a gesture is a double flick: two jerks
// along the same axis within FLICK_WINDOW_MS. The direction is the first jerk's.
// Flicks never switch hardware: ui.cpp maps them to app actions only (seek, skip, next track).
#pragma once
#include <stdint.h>

enum FlickDir { FLICK_NONE, FLICK_LEFT, FLICK_RIGHT, FLICK_UP, FLICK_DOWN };

#ifndef FLICK_JOLT
#define FLICK_JOLT 1.10f        // g of change in one sample (the face's shake threshold)
#endif
#ifndef FLICK_WINDOW_MS
#define FLICK_WINDOW_MS 900
#endif
#ifndef FLICK_SIGN
#define FLICK_SIGN 1.0f         // flip if flicks come out mirrored on the real board
#endif

// One IMU sample's change in screen axes (+x right, +y down, in g) and its total jolt.
// Returns a direction when a double flick completes, else FLICK_NONE.
int flick_feed(float dsx, float dsy, float jolt, uint32_t now_ms);
void flick_reset();
const char *flick_name(int dir);
