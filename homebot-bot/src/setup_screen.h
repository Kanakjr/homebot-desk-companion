// Setup overlay (lv_layer_top): how to reach the setup page. LVGL only, so the simulators render it.
#pragma once

// ssid/pass: the board's own setup network (pass may be empty when only the LAN address applies).
// url: where the settings page is, e.g. "http://192.168.4.1" or "http://homebot-bot.local".
void setup_screen_show(const char *ssid, const char *pass, const char *url);
void setup_screen_set_url(const char *url);  // update the address line while shown
void setup_screen_hide();
bool setup_screen_visible();
void setup_screen_set_on_close(void (*fn)());  // "Later" tapped (the overlay hides itself first)
