// Arduino-free UI v2 context, agent, and pop-in data types (shared by firmware and simulator).
#pragma once
#include <stdint.h>

struct TopProc {
  char name[20];
  float val;
};

struct ContextState {
  char face[12];    // orbit | crew | build | film | music | night | room
  char app[20];     // front app label (e.g. CURSOR, SPOTIFY)
  char line[48];    // short one-line context status
  float progress;   // 0..1 or -1 for day progress
  uint32_t accent;  // 0xRRGGBB
  bool pin;         // true when agent_waiting pins Crew
};

enum AgentRunState : uint8_t {
  AGENT_WORKING = 0,
  AGENT_WAITING = 1,
  AGENT_DONE = 2,
  AGENT_ERROR = 3
};

struct AgentInfo {
  char id[40];
  char repo[24];
  char provider[10];  // "claude" | "gemini"
  char task[40];
  char step[40];
  AgentRunState state;
  uint32_t since;
  char result[160];   // what a finished session did (one or two sentences), "" unknown
  int run_s;          // how long the run took (done) or has taken so far, -1 unknown
  int ago_s;          // finished this long ago, -1 unknown
  int edits;          // files edited in this run
  int bg;             // background tasks still running after it finished
};

// Today's totals over every session (hub: agent_day.py). runs < 0 = the hub doesn't send them.
struct AgentsToday {
  int runs, mins, edits;
  int commits;        // -1 unknown
  char hours[25];     // 24 digits, '0'..'4' = how busy that hour was
};

struct AgentsState {
  AgentInfo sessions[4];
  int count;
  int five_pct, five_reset_min;  // Claude's 5-hour limit, real figures only, -1 unknown
  int week_pct, week_reset_min;  // the weekly limit
  AgentsToday today;
};

struct PopinEvent {
  char kind[20];      // agent_waiting | agent_done | recap | build_done | build_fail | hot | ram | door
  char text[64];
  char mood[12];      // happy | surprised | worried
  char target[12];    // face to open on tap
  char id[40];        // optional session id for focus_session
};
