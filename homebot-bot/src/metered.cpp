// Metered-only entities (HB_METERED_ONLY): the board shows them, never switches them.
// Arduino-free so the simulators run the exact same check.
#include <string.h>
#include "homebot_api.h"
#include "settings.h"

// Exact, case-sensitive id match against the comma separated list.
static bool listed(const char *id) {
  if (!id || !*id) return false;
  const size_t n = strlen(id);
  const char *list = settings().metered;  // default HB_METERED_ONLY, editable in setup
  while (*list) {
    const char *end = strchr(list, ',');
    const size_t len = end ? (size_t)(end - list) : strlen(list);
    if (len == n && !strncmp(list, id, n)) return true;
    if (!end) break;
    list = end + 1;
  }
  return false;
}

bool hb_metered_only_id(const char *id) { return id && !strncmp(id, "switch.", 7) && listed(id); }
bool hb_metered_only(const HbEntity &e) { return e.kind == EntityKind::Switch && listed(e.id); }
