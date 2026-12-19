#include "flick.h"
#include <math.h>

static int s_first;          // direction of the first jerk, FLICK_NONE if none pending
static int s_jerks;          // jerks along that axis so far
static uint32_t s_first_at;

static bool same_axis(int a, int b) {
  return ((a == FLICK_LEFT || a == FLICK_RIGHT) && (b == FLICK_LEFT || b == FLICK_RIGHT)) ||
         ((a == FLICK_UP || a == FLICK_DOWN) && (b == FLICK_UP || b == FLICK_DOWN));
}

void flick_reset() { s_first = FLICK_NONE, s_jerks = 0; }

int flick_feed(float dsx, float dsy, float jolt, uint32_t now) {
  if (s_first != FLICK_NONE && now - s_first_at > FLICK_WINDOW_MS) flick_reset();
  if (jolt < FLICK_JOLT) return FLICK_NONE;
  const float ax = fabsf(dsx), ay = fabsf(dsy);
  if (ax < 0.6f && ay < 0.6f) return FLICK_NONE;          // mostly z: a tap on the desk
  if (ax < 1.5f * ay && ay < 1.5f * ax) return FLICK_NONE; // diagonal: not a deliberate flick
  const float sx = dsx * FLICK_SIGN, sy = dsy * FLICK_SIGN;
  const int dir = ax > ay ? (sx < 0 ? FLICK_LEFT : FLICK_RIGHT) : (sy < 0 ? FLICK_UP : FLICK_DOWN);
  if (s_first == FLICK_NONE || !same_axis(dir, s_first)) {
    s_first = dir, s_jerks = 1, s_first_at = now;
    return FLICK_NONE;
  }
  // The jerk back (the next sample, opposite sign) is part of the same flick: a double flick is
  // out-back-out, so the third jerk along the axis completes it.
  if (++s_jerks < 3) return FLICK_NONE;
  const int d = s_first;
  flick_reset();
  return d;
}

const char *flick_name(int d) {
  switch (d) {
    case FLICK_LEFT: return "left";
    case FLICK_RIGHT: return "right";
    case FLICK_UP: return "up";
    case FLICK_DOWN: return "down";
    default: return "none";
  }
}
