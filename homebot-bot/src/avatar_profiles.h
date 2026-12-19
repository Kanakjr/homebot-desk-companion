// Extensible Avatar Profile Registry for HomeBot UI v2 (Stepped Chonk Cat).
// Add new context-driven animations by appending a row to PROFILES[] in avatar_profiles.cpp.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "chonk_cat_stencils.h"
#include "companion_types.h"
#include "ctx_types.h"

struct AvatarProfile {
  const char *id;            // e.g. "orbit", "coding", "waiting", "build_run", ...
  uint32_t accent_hex;       // cat body tint (0xRRGGBB)
  uint32_t spark_hex;        // floating status pixel tint (0xRRGGBB)
  const ChonkFrameId *frames;
  uint8_t frame_count;
  uint16_t frame_ms;         // animation step interval
  int8_t bob_amp_x;          // subtle horizontal motion (px at full scale)
  int8_t bob_amp_y;          // subtle vertical motion (px at full scale)
  const char *fallback_text; // short smart context fallback
};

// Look up a profile by id (returns "orbit" profile if not found).
const AvatarProfile *avatar_profile_find(const char *id);

// Select the active profile from current companion context, agents, Mac stats, movie & night state.
const AvatarProfile *avatar_profile_pick(const ContextState &ctx, const AgentsState &ag,
                                         const MacStats &mac, bool mac_hot,
                                         bool movie_active, bool night_now,
                                         const char *event_text);

// Format a concise smart-context line (<= 34 chars) to show beneath the avatar.
void avatar_profile_caption(const AvatarProfile *p, const ContextState &ctx,
                            const AgentsState &ag, const MacStats &mac,
                            bool mac_hot, bool movie_active, const char *movie_title,
                            bool night_now, int pm25, const char *event_text,
                            char *out, size_t out_len);
