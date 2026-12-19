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
};

struct AgentsState {
  AgentInfo sessions[4];
  int count;
  int usage_pct;         // Claude 5h estimate, -1 unknown
  int resets_in_min;     // -1 unknown
  int gemini_usage_pct;  // Gemini 5h activity estimate, -1 unknown
};

struct PopinEvent {
  char kind[20];      // agent_waiting | agent_done | build_done | build_fail | hot | ram | door
  char text[64];
  char mood[12];      // happy | surprised | worried
  char target[12];    // face to open on tap
  char id[40];        // optional session id for focus_session
};
