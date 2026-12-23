// Full-screen pixel cat that follows a voice assistant running on the Mac. Black screen with a
// glow and an animated pixel ring: red listening, purple thinking, green speaking. The board has no microphone or speaker; it only shows the state the
// companion sends ({"t":"voice","state":...}). Everything here runs with the LVGL lock held.
#pragma once

// "wake" (same as listening) | "listening" | "thinking" | "speaking" show the cat; anything else hides it.
void voice_face_show(const char *state);
bool voice_face_visible();
