// Animated character face for HomeBot Bot (the first page after boot).
//
// Two big glowing eyes drawn procedurally into one LVGL object, in the spirit of
// FluxGarage RoboEyes: rounded-rect eyes, black "eyelid" shapes cut over them for
// the moods, a spring-smoothed shape per frame, and only the changed area redrawn.
//
// Everything here runs in the LVGL task (call with the LVGL lock held).
// It never sends commands to HomeBot: it only reads what ui.cpp passes in.
#pragma once
#include <lvgl.h>
#include "homebot_api.h"

enum class FaceMood : uint8_t { Neutral, Happy, Sleepy, Worried, Surprised, Curious, Love, Dizzy, Asleep };

// One-shot animations that play over the current mood, then hand back to it.
enum class FaceReaction : uint8_t { None, Pet, Love, Surprise, Dizzy, Yawn, LookAround, Curious, Wake, Worry, Cheer };

// Builds the face on the Home screen: a full-size touch object (gaze follows the finger) and
// Pumpkin centred cat_dy px below the middle. Taps, swipes and long presses are ui.cpp's:
// it calls face_tap() for a pet.
void face_build(lv_obj_t *tile, int cat_dy);
lv_obj_t *face_obj();
void face_tap();  // pet (or wake a sleeping cat)
// Steer the gaze (-1..1 per axis; 0,0 = at you) while on, e.g. toward a scene-wheel segment.
void face_look(bool on, float gx = 0, float gy = 0);
// The Mac is running hot: worried, looking down.
void face_set_mac_hot(bool hot);

// The tile is showing and the screen is on. The animation timer only runs while true.
void face_set_visible(bool visible);

// Latest accelerometer sample in g (from ui.cpp's IMU tick, ~10 Hz) and the jolt since the
// previous sample (sum of |delta| per axis).
void face_imu(float x, float y, float z, float jolt);
// Board axes to screen axes (+x right, +y down), the same transform the eyes use.
void face_screen_axes(float x, float y, float *sx, float *sy);

// Screen power: off (face-down or timeout) closes the eyes; back on plays a wake-up stretch.
void face_on_sleep();
void face_on_wake();
void face_on_face_down();       // board just turned over: close the eyes before the screen goes off
void face_on_dim(bool dimmed);  // idle dim: drowsy, or asleep at night

// Home state from HomeBot. Reacts to changes (door opened, lights on, air got bad), not to state.
void face_on_snapshot(const HbSnapshot &snap);
void face_on_status(const char *text, bool online);
void face_on_goodnight();  // Good Night scene/skill or chat ran: sleepy until morning

// Speech bubble under the eyes (ASCII text; truncated to two short lines).
void face_say(const char *text);

// For the desktop simulator: force a base mood / start a reaction.
void face_debug_mood(FaceMood m);
void face_react(FaceReaction r);
