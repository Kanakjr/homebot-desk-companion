// Companion wire protocol parser shared by the firmware and the simulator. See companion_proto.cpp.
#pragma once

// Parse one JSON line from the hub (np, tick, sys, context, agents, event, tiles_meta, tile) and
// update the UI. Takes the LVGL lock itself; unknown or malformed lines are ignored.
void companion_handle_line(const char *line);
