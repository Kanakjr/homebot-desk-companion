// Adapted from Waveshare ESP32-S3-Touch-AMOLED-1.43 07_LVGL_Test (lcd_bsp.c).
// Changes: no demo, exported LVGL lock, brightness control, and our own 270-degree
// rotation in flush_cb instead of LVGL's sw_rotate.
//
// Why not sw_rotate: LVGL 8 rotates partial areas in chunks sized by
// LV_DISP_ROT_MAX_BUF, which can have odd widths (this panel needs even-aligned
// windows) and uses a malloc'd buffer that lands in PSRAM, which is then DMA'd
// to the panel. Both show up as torn / ghosted overlays on screen.
#include "lcd_bsp.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_sh8601.h"
#include "lvgl.h"
#include "lcd_config.h"
#include "FT3168.h"
#include "read_lcd_id_bsp.h"
#include <assert.h>
#include <string.h>

#define LCD_HOST SPI2_HOST
#define SH8601_ID 0x86
#define CO5300_ID 0xff
// Screen rotation: HB_ROTATION in lcd_config.h.

static SemaphoreHandle_t lvgl_mux = NULL;
static uint8_t lcd_id = 0x00;
static esp_lcd_panel_io_handle_t s_io = NULL;
static lv_color_t *s_rot_buf = NULL;  // internal, DMA-capable; holds the rotated area during transfer

static const sh8601_lcd_init_cmd_t sh8601_lcd_init_cmds[] = {
  {0x11, (uint8_t[]){0x00}, 0, 120},
  {0x44, (uint8_t[]){0x01, 0xD1}, 2, 0},
  {0x35, (uint8_t[]){0x00}, 1, 0},
  {0x53, (uint8_t[]){0x20}, 1, 10},
  {0x51, (uint8_t[]){0x00}, 1, 10},
  {0x29, (uint8_t[]){0x00}, 0, 10},
  {0x51, (uint8_t[]){0x5A}, 1, 0},
};
static const sh8601_lcd_init_cmd_t co5300_lcd_init_cmds[] = {
  {0x11, (uint8_t[]){0x00}, 0, 80},
  {0xC4, (uint8_t[]){0x80}, 1, 0},
  {0x53, (uint8_t[]){0x20}, 1, 1},
  {0x63, (uint8_t[]){0xFF}, 1, 1},
  {0x51, (uint8_t[]){0x00}, 1, 1},
  {0x29, (uint8_t[]){0x00}, 0, 10},
  {0x51, (uint8_t[]){0x5A}, 1, 0},
};

static board_perf_t s_perf;
static volatile int64_t s_dma_start_us;

static bool notify_flush_ready(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *edata, void *ctx) {
  s_perf.dma_us_sum += (uint32_t)(esp_timer_get_time() - s_dma_start_us);
  lv_disp_flush_ready((lv_disp_drv_t *)ctx);
  return false;
}

static void flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_map) {
  esp_lcd_panel_handle_t panel = (esp_lcd_panel_handle_t)drv->user_data;
  // CO5300 panels have a 6px column offset.
  const int off = (lcd_id == SH8601_ID) ? 0 : 0x06;
#if HB_ROTATION
  // The rounder keeps both axes even/odd aligned, so the rotated window is too.
  const int w = area->x2 - area->x1 + 1;
  const int h = area->y2 - area->y1 + 1;
  const int64_t t0 = esp_timer_get_time();
#if HB_ROTATION == 270
  // Logical (x, y) -> panel (W-1-y, x). Same mapping LVGL used for ROT_270.
  for (int y = 0; y < h; y++) {
    const lv_color_t *src = color_map + y * w;
    lv_color_t *dst = s_rot_buf + (h - 1 - y);
    for (int x = 0; x < w; x++) dst[x * h] = src[x];
  }
  const int px1 = EXAMPLE_LCD_H_RES - 1 - area->y2;
  const int py1 = area->x1;
#else
  // Logical (x, y) -> panel (y, H-1-x): the 270 mapping turned another 180 degrees.
  for (int y = 0; y < h; y++) {
    const lv_color_t *src = color_map + y * w;
    lv_color_t *dst = s_rot_buf + (w - 1) * h + y;
    for (int x = 0; x < w; x++) dst[-x * h] = src[x];
  }
  const int px1 = area->y1;
  const int py1 = EXAMPLE_LCD_V_RES - 1 - area->x2;
#endif
  s_dma_start_us = esp_timer_get_time();
  s_perf.rot_us_sum += (uint32_t)(s_dma_start_us - t0);
  s_perf.flushes++;
  esp_lcd_panel_draw_bitmap(panel, px1 + off, py1, px1 + h + off, py1 + w, s_rot_buf);
#else
  esp_lcd_panel_draw_bitmap(panel, area->x1 + off, area->y1, area->x2 + off + 1, area->y2 + 1, color_map);
#endif
}

// The panel needs even-aligned start and odd-aligned end coordinates.
static void rounder_cb(lv_disp_drv_t *drv, lv_area_t *area) {
  area->x1 = (area->x1 >> 1) << 1;
  area->y1 = (area->y1 >> 1) << 1;
  area->x2 = ((area->x2 >> 1) << 1) + 1;
  area->y2 = ((area->y2 >> 1) << 1) + 1;
}

// ---- performance counters (read with board_perf_take) ----
static int64_t s_last_read_us;

// Called in a loop while LVGL waits for the previous flush to finish.
static void wait_cb(lv_disp_drv_t *drv) {
  static int64_t last;
  int64_t now = esp_timer_get_time();
  if (now - last < 500) s_perf.wait_us_sum += (uint32_t)(now - last);
  last = now;
}

static void monitor_cb(lv_disp_drv_t *drv, uint32_t time_ms, uint32_t px) {
  s_perf.frames++;
  s_perf.frame_ms_sum += time_ms;
  if (time_ms > s_perf.frame_ms_max) s_perf.frame_ms_max = time_ms;
  s_perf.px_sum += px;
}

static volatile bool s_touch_cancel;  // set by touch_cb, taken by the UI's touch hook

// BOOT key (GPIO0, the button that isn't RESET): pulled up, low while pressed. GPIO0 is a
// strapping pin, which only matters at power-on; reading it afterwards is fine. Nothing else on
// this board uses it (lcd_config.h).
bool board_boot_button(void) {
  static bool init;
  if (!init) {
    gpio_config_t c = {};
    c.pin_bit_mask = 1ULL << GPIO_NUM_0;
    c.mode = GPIO_MODE_INPUT;
    c.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&c);
    init = true;
  }
  return gpio_get_level(GPIO_NUM_0) == 0;
}

bool board_touch_take_cancel(void) {
  const bool c = s_touch_cancel;
  s_touch_cancel = false;
  return c;
}

void board_perf_take(board_perf_t *out) {
  board_lvgl_lock(-1);
  *out = s_perf;
  memset(&s_perf, 0, sizeof s_perf);
  board_lvgl_unlock();
}

// Touch runs in its own task at 100 Hz and queues every sample. LVGL only reads input between
// frames, so with direct reads a quick tap could start and end while a page was rendering and
// never be seen. The read callback drains the queue (continue_reading), so LVGL replays every
// press and release in order, however long the last frame took.
typedef struct {
  int16_t x, y;
  uint8_t pressed;
  uint8_t cancel;  // release forced by a run of I2C errors: the touch must do nothing
} touch_sample_t;
static QueueHandle_t s_touch_q;
static touch_sample_t s_touch_last = {0, 0, 0, 0};

#define TOUCH_POLL_MS 10
// Debounce against phantom touches: a contact must be seen on TOUCH_DOWN_N consecutive reads
// (40 ms) before LVGL hears of it, and a lift on TOUCH_UP_N reads, so one noisy sample can
// neither start a touch nor split a held one in two (which would look like a tap). I2C errors
// and off-panel reports count as "no news", not as a lift.
#define TOUCH_DOWN_N 4
#define TOUCH_UP_N 2
// The panel sometimes NACKs for seconds in a row. Holding a press through that would turn a
// lift into a long hold (the scene wheel) at a frozen point, so after this many errors in a
// row a press is released and marked cancelled.
#define TOUCH_ERR_RELEASE_N 5

static void touch_task(void *arg) {
  bool was_down = false;   // state reported to LVGL
  int run = 0;             // consecutive raw reads that disagree with was_down
  int errs = 0;            // consecutive I2C errors
  uint16_t x = 0, y = 0;
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(TOUCH_POLL_MS));
    const int64_t t0 = esp_timer_get_time();
    if (s_last_read_us) {
      uint32_t gap = (uint32_t)((t0 - s_last_read_us) / 1000);
      if (gap > s_perf.touch_gap_max_ms) s_perf.touch_gap_max_ms = gap;
    }
    s_last_read_us = t0;
    uint16_t rx, ry;
    const uint8_t r = getTouch(&rx, &ry);
    s_perf.touch_reads++;
    s_perf.touch_us_sum += (uint32_t)(esp_timer_get_time() - t0);
    if (r == TOUCH_ERROR) {
      s_perf.touch_errors++;
      if (++errs == TOUCH_ERR_RELEASE_N && was_down) {
        was_down = false;
        run = 0;
        touch_sample_t t = {0, 0, 0, 1};
        if (xQueueSend(s_touch_q, &t, 0) != pdTRUE) {
          touch_sample_t drop;
          xQueueReceive(s_touch_q, &drop, 0);
          xQueueSend(s_touch_q, &t, 0);
        }
      }
      continue;
    }
    errs = 0;
    const bool raw = r == 1;
    if (raw) x = rx, y = ry;
    if (raw == was_down) {
      if (run && !raw) s_perf.touch_ghosts++;   // a contact that never lasted 40 ms
      run = 0;
      if (!raw) continue;          // idle reads queue nothing
    } else {
      run++;
      if (raw && run < TOUCH_DOWN_N) continue;
      if (!raw && run < TOUCH_UP_N) continue;
      run = 0;
      was_down = raw;
    }
    // Here: a confirmed press, a move while pressed, or a confirmed release.
    touch_sample_t t = {0, 0, (uint8_t)was_down, 0};
    if (was_down) {
#if HB_ROTATION == 270
      t.x = y;
      t.y = EXAMPLE_LCD_H_RES - 1 - x;
#elif HB_ROTATION == 90
      t.x = EXAMPLE_LCD_V_RES - 1 - y;
      t.y = x;
#else
      t.x = x;
      t.y = y;
#endif
    }
    if (xQueueSend(s_touch_q, &t, 0) != pdTRUE && !was_down) {
      // Queue full (UI stalled): make sure the release isn't lost.
      touch_sample_t drop;
      xQueueReceive(s_touch_q, &drop, 0);
      xQueueSend(s_touch_q, &t, 0);
    }
  }
}

static void touch_cb(lv_indev_drv_t *drv, lv_indev_data_t *data) {
  touch_sample_t t;
  if (xQueueReceive(s_touch_q, &t, 0) == pdTRUE) {
    if (t.pressed) s_touch_last = t;
    else s_touch_last.pressed = 0;
    if (!t.pressed && t.cancel) s_touch_cancel = true;
    data->continue_reading = uxQueueMessagesWaiting(s_touch_q) > 0;
  }
  data->point.x = s_touch_last.x;
  data->point.y = s_touch_last.y;
  data->state = s_touch_last.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void tick_cb(void *arg) { lv_tick_inc(EXAMPLE_LVGL_TICK_PERIOD_MS); }

bool board_lvgl_lock(int timeout_ms) {
  assert(lvgl_mux && "board_display_init must be called first");
  const TickType_t ticks = (timeout_ms < 0) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
  return xSemaphoreTakeRecursive(lvgl_mux, ticks) == pdTRUE;
}

void board_lvgl_unlock(void) { xSemaphoreGiveRecursive(lvgl_mux); }

static void lvgl_task(void *arg) {
  uint32_t delay_ms = EXAMPLE_LVGL_TASK_MAX_DELAY_MS;
  for (;;) {
    if (board_lvgl_lock(-1)) {
      delay_ms = lv_timer_handler();
      board_lvgl_unlock();
    }
    if (delay_ms > EXAMPLE_LVGL_TASK_MAX_DELAY_MS) delay_ms = EXAMPLE_LVGL_TASK_MAX_DELAY_MS;
    if (delay_ms < EXAMPLE_LVGL_TASK_MIN_DELAY_MS) delay_ms = EXAMPLE_LVGL_TASK_MIN_DELAY_MS;
    vTaskDelay(pdMS_TO_TICKS(delay_ms));
  }
}

// QSPI write-command framing used by the SH8601 driver: 0x02 << 24 | cmd << 8
#define QSPI_CMD(c) ((0x02 << 24) | ((c) << 8))
static bool s_panel_asleep;
static int64_t s_panel_sleep_change_us;

// Level 0 also puts the panel to sleep (SLPIN: the AMOLED stops driving pixels; its memory is kept),
// any other level wakes it first (SLPOUT). The controller wants 120 ms between the two.
void board_set_brightness(uint8_t level) {
  if (!s_io) return;
  const int64_t since_ms = (esp_timer_get_time() - s_panel_sleep_change_us) / 1000;
  if (level > 0 && s_panel_asleep) {
    if (since_ms < 120) vTaskDelay(pdMS_TO_TICKS(120 - since_ms));
    esp_lcd_panel_io_tx_param(s_io, QSPI_CMD(0x11), NULL, 0);  // SLPOUT
    vTaskDelay(pdMS_TO_TICKS(10));                              // >= 5 ms before the next command
    s_panel_asleep = false;
    s_panel_sleep_change_us = esp_timer_get_time();
  }
  esp_lcd_panel_io_tx_param(s_io, QSPI_CMD(0x51), &level, 1);
  if (level == 0 && !s_panel_asleep) {
    if (since_ms < 120) vTaskDelay(pdMS_TO_TICKS(120 - since_ms));
    esp_lcd_panel_io_tx_param(s_io, QSPI_CMD(0x10), NULL, 0);  // SLPIN
    s_panel_asleep = true;
    s_panel_sleep_change_us = esp_timer_get_time();
  }
}

bool board_panel_asleep(void) { return s_panel_asleep; }

void board_display_init(void) {
  lcd_id = read_lcd_id();
  static lv_disp_draw_buf_t disp_buf;
  static lv_disp_drv_t disp_drv;

  const spi_bus_config_t buscfg = SH8601_PANEL_BUS_QSPI_CONFIG(
      EXAMPLE_PIN_NUM_LCD_PCLK, EXAMPLE_PIN_NUM_LCD_DATA0, EXAMPLE_PIN_NUM_LCD_DATA1,
      EXAMPLE_PIN_NUM_LCD_DATA2, EXAMPLE_PIN_NUM_LCD_DATA3,
      EXAMPLE_LCD_H_RES * EXAMPLE_LCD_V_RES * LCD_BIT_PER_PIXEL / 8);
  ESP_ERROR_CHECK_WITHOUT_ABORT(spi_bus_initialize(LCD_HOST, &buscfg, SPI_DMA_CH_AUTO));

  const esp_lcd_panel_io_spi_config_t io_config =
      SH8601_PANEL_IO_QSPI_CONFIG(EXAMPLE_PIN_NUM_LCD_CS, notify_flush_ready, &disp_drv);
  sh8601_vendor_config_t vendor_config = {.flags = {.use_qspi_interface = 1}};
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_config, &s_io));

  esp_lcd_panel_handle_t panel = NULL;
  const esp_lcd_panel_dev_config_t panel_config = {
      .reset_gpio_num = EXAMPLE_PIN_NUM_LCD_RST,
      .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
      .bits_per_pixel = LCD_BIT_PER_PIXEL,
      .vendor_config = &vendor_config,
  };
  const bool is_sh = (lcd_id == SH8601_ID);
  vendor_config.init_cmds = is_sh ? sh8601_lcd_init_cmds : co5300_lcd_init_cmds;
  vendor_config.init_cmds_size = is_sh ? sizeof(sh8601_lcd_init_cmds) / sizeof(sh8601_lcd_init_cmds[0])
                                       : sizeof(co5300_lcd_init_cmds) / sizeof(co5300_lcd_init_cmds[0]);
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_lcd_new_panel_sh8601(s_io, &panel_config, &panel));
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_lcd_panel_reset(panel));
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_lcd_panel_init(panel));
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_lcd_panel_disp_on_off(panel, true));

  lv_init();
  const size_t buf_px = EXAMPLE_LCD_H_RES * EXAMPLE_LVGL_BUF_HEIGHT;
  // All three buffers are internal RAM (see lcd_config.h). LVGL renders into one draw
  // buffer while the other is rotated into s_rot_buf and sent by SPI DMA.
  lv_color_t *buf1 = heap_caps_malloc(buf_px * sizeof(lv_color_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  lv_color_t *buf2 = heap_caps_malloc(buf_px * sizeof(lv_color_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  s_rot_buf = heap_caps_malloc(buf_px * sizeof(lv_color_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  assert(buf1 && buf2 && s_rot_buf);
  lv_disp_draw_buf_init(&disp_buf, buf1, buf2, buf_px);

  lv_disp_drv_init(&disp_drv);
  disp_drv.hor_res = EXAMPLE_LCD_H_RES;
  disp_drv.ver_res = EXAMPLE_LCD_V_RES;
  disp_drv.flush_cb = flush_cb;
  disp_drv.rounder_cb = rounder_cb;
  disp_drv.draw_buf = &disp_buf;
  disp_drv.monitor_cb = monitor_cb;
  disp_drv.wait_cb = wait_cb;
  disp_drv.user_data = panel;
  lv_disp_t *disp = lv_disp_drv_register(&disp_drv);

  static lv_indev_drv_t indev_drv;
  lv_indev_drv_init(&indev_drv);
  indev_drv.type = LV_INDEV_TYPE_POINTER;
  indev_drv.disp = disp;
  indev_drv.read_cb = touch_cb;
  // Watch-sized round screen: a finger drifts a few px during a tap, so require a clear
  // 12 px move before a tap turns into a scroll (default 10), and keep flicks lively.
  indev_drv.scroll_limit = 12;
  indev_drv.scroll_throw = 8;
  indev_drv.long_press_time = 450;
  s_touch_q = xQueueCreate(64, sizeof(touch_sample_t));
  assert(s_touch_q);
  lv_indev_t *touch = lv_indev_drv_register(&indev_drv);
  lv_timer_set_period(touch->driver->read_timer, 10);

  const esp_timer_create_args_t tick_args = {.callback = &tick_cb, .name = "lvgl_tick"};
  esp_timer_handle_t tick_timer = NULL;
  ESP_ERROR_CHECK(esp_timer_create(&tick_args, &tick_timer));
  ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer, EXAMPLE_LVGL_TICK_PERIOD_MS * 1000));

  lvgl_mux = xSemaphoreCreateRecursiveMutex();
  assert(lvgl_mux);
  // Bigger stack than the demo: our UI builds a fair number of widgets.
  xTaskCreatePinnedToCore(lvgl_task, "lvgl", 8 * 1024, NULL, EXAMPLE_LVGL_TASK_PRIORITY, NULL, 1);
  // Above LVGL's priority so a long render can't delay sampling.
  xTaskCreatePinnedToCore(touch_task, "touch", 3 * 1024, NULL, EXAMPLE_LVGL_TASK_PRIORITY + 2, NULL, 1);
}
