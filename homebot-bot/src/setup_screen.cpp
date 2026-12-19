// Setup overlay. See setup_screen.h.
#include "setup_screen.h"
#include <lvgl.h>
#include <stdio.h>
#include <string.h>
#include "fonts/hb_fonts.h"

static lv_obj_t *s_root, *s_qr, *s_ssid, *s_pass, *s_url;
static void (*s_on_close)();

static void close_cb(lv_event_t *) {
  setup_screen_hide();
  if (s_on_close) s_on_close();
}

static lv_obj_t *label(lv_obj_t *p, const lv_font_t *f, uint32_t col, int y) {
  lv_obj_t *l = lv_label_create(p);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_width(l, 320);
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
  return l;
}

static void build() {
  s_root = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_root);
  lv_obj_set_size(s_root, 466, 466);
  lv_obj_center(s_root);
  lv_obj_set_style_bg_color(s_root, lv_color_hex(0x0b0a10), 0);
  lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(s_root, LV_RADIUS_CIRCLE, 0);
  lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);  // swallow touches meant for the page underneath
  lv_obj_clear_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *t = label(s_root, &hb_inter_24, 0xf5b971, -172);
  lv_label_set_text(t, "Join to set up");

  // White quiet zone around the code so phone cameras lock on quickly on the black AMOLED.
  lv_obj_t *pad = lv_obj_create(s_root);
  lv_obj_remove_style_all(pad);
  lv_obj_set_size(pad, 152, 152);
  lv_obj_set_style_bg_color(pad, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(pad, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(pad, 12, 0);
  lv_obj_align(pad, LV_ALIGN_CENTER, 0, -64);
  s_qr = lv_qrcode_create(pad, 132, lv_color_black(), lv_color_white());
  lv_obj_center(s_qr);

  s_ssid = label(s_root, &hb_inter_24, 0xf4f1ec, 38);
  s_pass = label(s_root, &hb_inter_20, 0xb9b3ad, 72);
  s_url = label(s_root, &hb_inter_20, 0x8fd3ff, 104);

  lv_obj_t *b = lv_btn_create(s_root);
  lv_obj_remove_style_all(b);
  lv_obj_set_size(b, 150, 60);  // 11.5 x 4.6 mm: clears the 7 mm minimum height with room to spare
  lv_obj_set_style_bg_color(b, lv_color_hex(0x26232e), 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(b, 30, 0);
  lv_obj_align(b, LV_ALIGN_CENTER, 0, 170);
  lv_obj_add_event_cb(b, close_cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_set_ext_click_area(b, 12);
  lv_obj_t *bl = lv_label_create(b);
  lv_obj_set_style_text_font(bl, &hb_inter_20, 0);
  lv_obj_set_style_text_color(bl, lv_color_hex(0xf4f1ec), 0);
  lv_label_set_text(bl, "Later");
  lv_obj_center(bl);
}

void setup_screen_show(const char *ssid, const char *pass, const char *url) {
  if (!s_root) build();
  char qr[160];
  if (ssid && ssid[0]) {
    // Standard Wi-Fi QR: the phone camera offers to join the setup network.
    snprintf(qr, sizeof qr, "WIFI:T:%s;S:%s;P:%s;;", pass && pass[0] ? "WPA" : "nopass", ssid, pass ? pass : "");
    lv_label_set_text(s_ssid, ssid);
    lv_label_set_text_fmt(s_pass, pass && pass[0] ? "Password  %s" : "%s", pass && pass[0] ? pass : "open network");
  } else {
    snprintf(qr, sizeof qr, "%s", url ? url : "");
    lv_label_set_text(s_ssid, "Scan or open");
    lv_label_set_text(s_pass, "");
  }
  lv_qrcode_update(s_qr, qr, strlen(qr));
  setup_screen_set_url(url);
  lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_root);
}

void setup_screen_set_url(const char *url) {
  if (!s_url) return;
  char buf[80];
  const char *u = url ? url : "";
  if (!strncmp(u, "http://", 7)) u += 7;
  snprintf(buf, sizeof buf, "then open %s", u);
  lv_label_set_text(s_url, buf);
}

void setup_screen_hide() {
  if (s_root) lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}

bool setup_screen_visible() { return s_root && !lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN); }

void setup_screen_set_on_close(void (*fn)()) { s_on_close = fn; }
