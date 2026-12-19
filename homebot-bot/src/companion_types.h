// Plain data shared by the companion link and movie mode (no Arduino deps: the simulator uses it).
#pragma once

struct NowPlaying {
  char state[8];    // playing / paused / idle
  char title[64];
  char sub[48];     // "S1 E2" or year
  char kind[10];    // movie / episode
  float dur, pos;   // seconds
  int vol;          // 0..100, -1 unknown
  // Skip markers from the player's "skip" plugin (seconds): intro / recap / credits.
  struct Seg { char type[8]; float start, end; } seg[4];
  int seg_n;
};

// Mac health from the companion ({"t":"sys"}), for the Mac rings. -1 = unknown.
struct MacStats {
  int cpu, ram, disk;  // percent
  int therm;           // macOS thermal state 0 nominal, 1 fair, 2 serious, 3 critical
  int bright;          // main monitor brightness 0..100, -1 unknown
};
