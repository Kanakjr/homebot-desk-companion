// Board support: SH8601/CO5300 QSPI AMOLED + FT3168 touch + LVGL 8 port.
// Adapted from Waveshare's 07_LVGL_Test demo for the ESP32-S3-Touch-AMOLED-1.43.
// Swap this folder to port HomeBot Bot to another board (e.g. 1.43C / 1.75C).
#ifndef LCD_BSP_H
#define LCD_BSP_H
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Initialises panel, touch input device, LVGL and the LVGL task.
// Call Touch_Init() first.
void board_display_init(void);

// Every LVGL call made outside the LVGL task must hold this lock.
bool board_lvgl_lock(int timeout_ms);  // -1 = wait forever
void board_lvgl_unlock(void);

// 0..255 panel brightness (AMOLED register 0x51).
void board_set_brightness(uint8_t level);  // 0 also sleeps the panel (SLPIN); > 0 wakes it
bool board_panel_asleep(void);

// Rendering and touch counters since the last call (for the serial perf log).
typedef struct {
  uint32_t frames, frame_ms_sum, frame_ms_max, px_sum;     // LVGL refreshes (render + flush)
  uint32_t touch_reads, touch_us_sum, touch_gap_max_ms;    // touch panel reads
  uint32_t touch_errors, touch_ghosts;                     // I2C/garbage reads; contacts too short to count
  uint32_t flushes, rot_us_sum, dma_us_sum;                // per-chunk rotate copy and SPI transfer
  uint32_t wait_us_sum;                                    // LVGL blocked waiting for the previous flush
} board_perf_t;
void board_perf_take(board_perf_t *out);

// True once after the touch driver forced a release because the panel stopped answering:
// the read callback's caller should treat that release as cancelled (no tap, no scene).
bool board_touch_take_cancel(void);
// The BOOT key is down right now (GPIO0; debounce in the caller).
bool board_boot_button(void);

#ifdef __cplusplus
}
#endif

#endif
