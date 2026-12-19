// HomeBot Bot: a round touch remote + assistant for the HomeBot home server.
// Board: Waveshare ESP32-S3-Touch-AMOLED-1.43 (466x466 AMOLED, FT3168 touch).
// See README.md for setup. Secrets live in secrets.h (git-ignored).
#include "src/board/lcd_bsp.h"
#include "src/board/FT3168.h"
#include "src/board/imu.h"
#include "src/homebot_api.h"
#include "src/ui.h"
#include "src/companion.h"
#include "src/settings.h"
#include "src/provision.h"

void setup() {
  Serial.begin(115200);
  Serial.printf("[homebot] boot, firmware %s, reset reason %d\n", HB_FW_VERSION, (int)esp_reset_reason());
  settings_begin();
  Serial.printf("[homebot] settings: wifi %s, homebot %s, companion %s%s\n", settings_has_wifi() ? "yes" : "no",
                settings_has_homebot() ? "yes" : "no", settings().comp_token[0] ? "yes" : "no",
                settings_demo() ? " (demo mode)" : "");
  Touch_Init();
  if (imu_init()) {
    float x, y, z;
    delay(50);
    imu_read(&x, &y, &z);
    Serial.printf("[homebot] imu ok, accel g: %.2f %.2f %.2f\n", x, y, z);
  } else {
    Serial.println("[homebot] imu not found");
  }
  board_display_init();
  Serial.printf("[homebot] internal heap free after display: %u\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

  if (board_lvgl_lock(-1)) {
    ui_init();
    board_lvgl_unlock();
  }
  provision_begin();  // Improv serial, setup network, settings page, OTA
  hb_begin();  // Wi-Fi + HomeBot polling on a background task
  companion_begin();  // movie mode: link to the companion service on the Mac
#ifdef HB_BENCH
  xTaskCreatePinnedToCore(bench_task, "bench", 4096, nullptr, 1, nullptr, 0);
#endif
}

// Serial perf log every 5 s while something was drawn: frame time and touch sampling.
static void perf_log() {
  board_perf_t p;
  board_perf_take(&p);
  if (!p.frames && !p.touch_reads) return;
  Serial.printf("[perf] %lu frames, avg %lu ms, max %lu ms, avg %lu px | touch %lu reads, max gap %lu ms, avg read %lu us, %lu i2c errors, %lu ghosts dropped\n",
                (unsigned long)p.frames, (unsigned long)(p.frames ? p.frame_ms_sum / p.frames : 0),
                (unsigned long)p.frame_ms_max, (unsigned long)(p.frames ? p.px_sum / p.frames : 0),
                (unsigned long)p.touch_reads, (unsigned long)p.touch_gap_max_ms,
                (unsigned long)(p.touch_reads ? p.touch_us_sum / p.touch_reads : 0),
                (unsigned long)p.touch_errors, (unsigned long)p.touch_ghosts);
  Serial.printf("[perf] internal heap free %u, lowest since boot %u%s\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                board_panel_asleep() ? " | panel asleep" : "");
}

#ifdef HB_BENCH
// `make flash BENCH=1`: open every screen on its own (read-only API calls only),
// logging per-swipe frame times. Touch nothing while it runs.
static void bench_task(void *) {
  vTaskDelay(pdMS_TO_TICKS(12000));  // let Wi-Fi and the first poll settle
  board_perf_t p;
  for (int round = 0; round < 1; round++) {
    for (int step = 1; step <= 2 * (UI_SCREEN_COUNT - 1); step++) {
      int page = step % 2 ? (step + 1) / 2 : 0;  // Home -> overlay -> Home -> next overlay ...
      board_perf_take(&p);
      if (board_lvgl_lock(-1)) {
        ui_bench_goto(page);
        board_lvgl_unlock();
      }
      vTaskDelay(pdMS_TO_TICKS(700));
      board_perf_take(&p);
      Serial.printf("[bench] go to screen %d: %lu frames in 700 ms, avg %lu ms, max %lu ms, avg %lu px, touch max gap %lu ms"
                    " | per frame: rotate %lu ms, spi %lu ms, lvgl waited %lu ms\n",
                    page, (unsigned long)p.frames, (unsigned long)(p.frames ? p.frame_ms_sum / p.frames : 0),
                    (unsigned long)p.frame_ms_max, (unsigned long)(p.frames ? p.px_sum / p.frames : 0),
                    (unsigned long)p.touch_gap_max_ms, (unsigned long)(p.frames ? p.rot_us_sum / 1000 / p.frames : 0),
                    (unsigned long)(p.frames ? p.dma_us_sum / 1000 / p.frames : 0),
                    (unsigned long)(p.frames ? p.wait_us_sum / 1000 / p.frames : 0));
      vTaskDelay(pdMS_TO_TICKS(800));
    }
  }
  // Per-widget cost: full redraw of each page, then again with each top-level widget hidden.
  for (int page = 0; page < UI_SCREEN_COUNT; page++) {
    board_lvgl_lock(-1);
    ui_bench_goto_now(page);
    lv_obj_t *tile = ui_bench_tile(page);
    auto full = [] {
      int64_t t0 = esp_timer_get_time();
      for (int k = 0; k < 4; k++) {
        lv_obj_invalidate(lv_scr_act());
        lv_refr_now(nullptr);
      }
      return (uint32_t)((esp_timer_get_time() - t0) / 4000);
    };
    full();
    extern volatile uint32_t fast_ring_ms;
    fast_ring_ms = 0;
    uint32_t base = full();
    Serial.printf("[bench] page %d full redraw %lu ms (rings %lu ms)\n", page, (unsigned long)base,
                  (unsigned long)(fast_ring_ms / 4));
    for (uint32_t c = 0; c < lv_obj_get_child_cnt(tile); c++) {
      lv_obj_t *o = lv_obj_get_child(tile, c);
      if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) continue;
      lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
      uint32_t t = full();
      lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
      // Yield between measurements: a multi-second busy loop here trips the idle-task watchdog.
      board_lvgl_unlock();
      vTaskDelay(pdMS_TO_TICKS(20));
      board_lvgl_lock(-1);
      if (base > t + 2)
        Serial.printf("[bench]    child %lu %dx%d (%lu kids): %lu ms\n", (unsigned long)c, (int)lv_obj_get_width(o),
                      (int)lv_obj_get_height(o), (unsigned long)lv_obj_get_child_cnt(o), (unsigned long)(base - t));
    }
    board_lvgl_unlock();
    vTaskDelay(pdMS_TO_TICKS(50));
  }
  board_lvgl_lock(-1);
  lv_obj_t *tv = ui_bench_tile(0);  // Home
  lv_obj_add_flag(tv, LV_OBJ_FLAG_HIDDEN);
  lv_obj_invalidate(lv_scr_act());
  lv_refr_now(nullptr);
  int64_t t0 = esp_timer_get_time();
  for (int k = 0; k < 4; k++) {
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(nullptr);
  }
  Serial.printf("[bench] empty black screen redraw %lu ms\n", (unsigned long)((esp_timer_get_time() - t0) / 4000));
  lv_obj_clear_flag(tv, LV_OBJ_FLAG_HIDDEN);
  ui_bench_goto_now(0);
  board_lvgl_unlock();
  Serial.println("[bench] done");
  vTaskDelete(nullptr);
}
#endif

void loop() {
  // Everything runs in the LVGL and network tasks; this only prints the perf log.
  vTaskDelay(pdMS_TO_TICKS(5000));
#ifndef HB_BENCH
  perf_log();
#endif
}
