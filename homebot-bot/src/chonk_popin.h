// Stepped Chonk Cat pop-in overlay widget (renders on lv_layer_top with partial redraws).
#pragma once
#include <lvgl.h>
#include "ctx_types.h"

void chonk_popin_init();
void chonk_popin_show(const PopinEvent &ev, uint32_t accent_hex = 0xe07a5f);
void chonk_popin_dismiss();
bool chonk_popin_visible();
// Called when the user taps the pop-in (before it hides), with the event it was showing.
void chonk_popin_set_on_tap(void (*fn)(const PopinEvent &ev));
