#ifndef LCD_CONFIG_H
#define LCD_CONFIG_H

#define EXAMPLE_LCD_H_RES              466
#define EXAMPLE_LCD_V_RES              466

#define LCD_BIT_PER_PIXEL              16

#define EXAMPLE_PIN_NUM_LCD_CS            9
#define EXAMPLE_PIN_NUM_LCD_PCLK          10 
#define EXAMPLE_PIN_NUM_LCD_DATA0         11
#define EXAMPLE_PIN_NUM_LCD_DATA1         12
#define EXAMPLE_PIN_NUM_LCD_DATA2         13
#define EXAMPLE_PIN_NUM_LCD_DATA3         14
#define EXAMPLE_PIN_NUM_LCD_RST           21
#define EXAMPLE_PIN_NUM_BK_LIGHT          (-1)

// Two draw buffers + one rotate buffer, all in internal DMA RAM (rendering into PSRAM is
// slower). 24 lines = ~22 KB each, ~67 KB total (the old 58-line rotate buffer alone was
// 54 KB). Fewer, taller chunks cut LVGL's per-chunk overhead (30 lines was ~10% faster
// again but left too little internal heap for Wi-Fi).
#define EXAMPLE_LVGL_BUF_HEIGHT        24
#define EXAMPLE_LVGL_TICK_PERIOD_MS    2                          //Timer time
#define EXAMPLE_LVGL_TASK_MAX_DELAY_MS 500                        //LVGL Indicates the maximum time for a task to run
#define EXAMPLE_LVGL_TASK_MIN_DELAY_MS 1                          //LVGL Minimum time to run a task
#define EXAMPLE_LVGL_TASK_STACK_SIZE   (4 * 1024)                 //LVGL runs the task stack
#define EXAMPLE_LVGL_TASK_PRIORITY     2                          //LVGL Running task priority

#define I2C_ADDR_FT3168 0x38
#define EXAMPLE_PIN_NUM_TOUCH_SCL 48
#define EXAMPLE_PIN_NUM_TOUCH_SDA 47

// Screen rotation done in flush_cb (and mirrored for touch): 270 = Waveshare demo orientation
// (USB-C at the bottom), 90 = turned 180 degrees (board plugged straight into a USB-C port
// on the underside of a monitor, so the connector is at the top).
#ifndef HB_ROTATION
#define HB_ROTATION 90
#endif

#endif
