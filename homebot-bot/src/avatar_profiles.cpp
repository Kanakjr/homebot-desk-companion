// Data-driven Avatar Profile Registry (10 curated context-driven Stepped Chonk Cat profiles).
// To add a new app or hook animation later, add a frame list and one entry to PROFILES[].
#include "avatar_profiles.h"
#include <stdio.h>
#include <string.h>

static const ChonkFrameId F_ORBIT[]      = { CHONK_IDLE_0, CHONK_IDLE_0, CHONK_IDLE_1, CHONK_BLINK, CHONK_IDLE_0, CHONK_IDLE_1 };
static const ChonkFrameId F_CODING[]     = { CHONK_WORKING_0, CHONK_WORKING_1, CHONK_WORKING_0, CHONK_WORKING_1, CHONK_BLINK };
static const ChonkFrameId F_WAITING[]    = { CHONK_WAITING_0, CHONK_WAITING_1 };
static const ChonkFrameId F_BUILD_RUN[]  = { CHONK_RUN_0, CHONK_RUN_1, CHONK_RUN_2 };
static const ChonkFrameId F_BUILD_OK[]   = { CHONK_HAPPY_0, CHONK_HAPPY_1, CHONK_DONE, CHONK_HAPPY_1 };
static const ChonkFrameId F_BUILD_FAIL[] = { CHONK_ERROR, CHONK_WORRIED };
static const ChonkFrameId F_MUSIC[]      = { CHONK_HAPPY_0, CHONK_IDLE_0, CHONK_HAPPY_1, CHONK_IDLE_1 };
static const ChonkFrameId F_CINEMA[]     = { CHONK_IDLE_0, CHONK_BLINK, CHONK_IDLE_1, CHONK_IDLE_0 };
static const ChonkFrameId F_HOT[]        = { CHONK_ERROR, CHONK_WORRIED, CHONK_WORRIED };
static const ChonkFrameId F_HOMEBOT[]    = { CHONK_SLEEP_0 };

static const AvatarProfile PROFILES[] = {
  { "orbit",      0xe07a5f, 0xffd166, F_ORBIT,      6, 420,  0,  3, "All good" },
  { "coding",     0x34d399, 0xffd166, F_CODING,     5, 280,  0, -4, "Coding" },
  { "waiting",    0xf59e0b, 0xfde68a, F_WAITING,    2, 240,  4, -6, "Needs input" },
  { "build_run",  0xb79cff, 0xe9d5ff, F_BUILD_RUN,  3, 210,  7, -5, "Building..." },
  { "build_ok",   0x34d399, 0xffd166, F_BUILD_OK,   4, 240,  0, -8, "Build passed" },
  { "build_fail", 0xef4444, 0xfecaca, F_BUILD_FAIL, 2, 220,  5,  0, "Build failed" },
  { "music",      0x5fd4e6, 0xa5f3fc, F_MUSIC,      4, 300,  6, -4, "Now playing" },
  { "cinema",     0xf2994a, 0xfde68a, F_CINEMA,     4, 520,  0,  2, "Movie night" },
  { "hot",        0xf97316, 0xef4444, F_HOT,        3, 200,  3,  3, "Running hot" },
  { "homebot",    0x818cf8, 0xc7d2fe, F_HOMEBOT,    1, 900,  0,  2, "Quiet night" },
  { "3d_print",   0x38bdf8, 0xbae6fd, F_CODING,     5, 320,  0, -3, "3D printing" },
};
static const int PROFILE_COUNT = (int)(sizeof(PROFILES) / sizeof(PROFILES[0]));

const AvatarProfile *avatar_profile_find(const char *id) {
  if (id && id[0]) {
    for (int i = 0; i < PROFILE_COUNT; i++) {
      if (!strcmp(PROFILES[i].id, id)) return &PROFILES[i];
    }
  }
  return &PROFILES[0];  // default: orbit
}

static bool is_coding_app(const char *app) {
  if (!app || !app[0]) return false;
  return strcasestr(app, "cursor") || strcasestr(app, "code") || strcasestr(app, "xcode") ||
         strcasestr(app, "terminal") || strcasestr(app, "iterm") || strcasestr(app, "ghostty") ||
         strcasestr(app, "zed") || strcasestr(app, "warp") || strcasestr(app, "claude") ||
         strcasestr(app, "windsurf");
}

const AvatarProfile *avatar_profile_pick(const ContextState &ctx, const AgentsState &ag,
                                         const MacStats &mac, bool mac_hot,
                                         bool movie_active, bool night_now,
                                         const char *event_text) {
  (void)mac;
  if (movie_active || !strcmp(ctx.face, "film")) return avatar_profile_find("cinema");
  if (mac_hot) return avatar_profile_find("hot");

  for (int i = 0; i < ag.count; i++) {
    if (ag.sessions[i].state == AGENT_WAITING) return avatar_profile_find("waiting");
    if (ag.sessions[i].state == AGENT_ERROR) return avatar_profile_find("build_fail");
  }
  if (!strcmp(ctx.face, "crew") && ctx.pin) return avatar_profile_find("waiting");
  if (!strcmp(ctx.face, "build")) return avatar_profile_find("build_run");
  if (!strcmp(ctx.face, "music")) return avatar_profile_find("music");
  if (ag.count > 0 || !strcmp(ctx.face, "crew") || is_coding_app(ctx.app)) return avatar_profile_find("coding");
  if (night_now || !strcmp(ctx.face, "night") || (event_text && event_text[0])) return avatar_profile_find("homebot");
  return avatar_profile_find("orbit");
}

void avatar_profile_caption(const AvatarProfile *p, const ContextState &ctx,
                            const AgentsState &ag, const MacStats &mac,
                            bool mac_hot, bool movie_active, const char *movie_title,
                            bool night_now, int pm25, const char *event_text,
                            char *out, size_t out_len) {
  if (!p || !out || out_len == 0) return;

  if (!strcmp(p->id, "cinema")) {
    if (movie_title && movie_title[0]) snprintf(out, out_len, "%s", movie_title);
    else if (ctx.line[0]) snprintf(out, out_len, "%s", ctx.line);
    else snprintf(out, out_len, "Movie night");
    return;
  }
  if (!strcmp(p->id, "music")) {
    if (ctx.line[0]) snprintf(out, out_len, "%s", ctx.line);
    else snprintf(out, out_len, "Spotify playing");
    return;
  }
  if (!strcmp(p->id, "waiting")) {
    for (int i = 0; i < ag.count; i++) {
      if (ag.sessions[i].state == AGENT_WAITING) {
        const char *repo = ag.sessions[i].repo[0] ? ag.sessions[i].repo : "Claude";
        snprintf(out, out_len, "Input · %s", repo);
        return;
      }
    }
    snprintf(out, out_len, "Needs your input");
    return;
  }
  if (!strcmp(p->id, "build_run")) {
    if (ctx.line[0]) {
      if (ctx.progress >= 0.0f && ctx.progress <= 1.0f) {
        snprintf(out, out_len, "%s %d%%", ctx.line, (int)(ctx.progress * 100.0f));
      } else {
        snprintf(out, out_len, "%s", ctx.line);
      }
      return;
    }
    snprintf(out, out_len, "Building...");
    return;
  }
  if (!strcmp(p->id, "hot") || mac_hot) {
    if (mac.cpu >= 0) snprintf(out, out_len, "Hot · CPU %d%%", mac.cpu);
    else snprintf(out, out_len, "Running hot");
    return;
  }
  if (!strcmp(p->id, "coding")) {
    const char *app = ctx.app[0] ? ctx.app : "Coding";
    if (ag.count > 0) {
      const AgentInfo &a = ag.sessions[0];
      if (a.repo[0]) snprintf(out, out_len, "%s · %d agent%s", a.repo, ag.count, ag.count == 1 ? "" : "s");
      else snprintf(out, out_len, "%s · %d active", app, ag.count);
    } else if (ctx.line[0]) {
      snprintf(out, out_len, "%s", ctx.line);
    } else {
      snprintf(out, out_len, "%s active", app);
    }
    return;
  }
  if (!strcmp(p->id, "homebot")) {
    if (event_text && event_text[0]) {
      snprintf(out, out_len, "%s", event_text);
    } else if (night_now && pm25 >= 0) {
      snprintf(out, out_len, "Quiet night · Air %d", pm25);
    } else if (night_now) {
      snprintf(out, out_len, "Quiet night");
    } else if (pm25 >= 0) {
      snprintf(out, out_len, "Air %d ug/m3", pm25);
    } else {
      snprintf(out, out_len, "HomeBot calm");
    }
    return;
  }
  // Default: orbit
  if (ctx.app[0] && strcasecmp(ctx.app, "MAC MINI") != 0 && mac.cpu >= 0) {
    snprintf(out, out_len, "%s · CPU %d%%", ctx.app, mac.cpu);
  } else if (mac.cpu >= 0) {
    snprintf(out, out_len, "All good · CPU %d%%", mac.cpu);
  } else {
    snprintf(out, out_len, "%s", p->fallback_text);
  }
}
