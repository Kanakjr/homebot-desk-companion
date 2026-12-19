#include "FT3168.h"
#include "esp_err.h"
#include "lcd_config.h"

#define TEST_I2C_PORT I2C_NUM_0

uint8_t I2C_writr_buff(uint8_t addr,uint8_t reg,uint8_t *buf,uint8_t len)
{
  uint8_t ret;
  uint8_t *pbuf = (uint8_t*)malloc(len+1);
  pbuf[0] = reg;
  for(uint8_t i = 0; i<len; i++)
  {
    pbuf[i+1] = buf[i];
  }
  ret = i2c_master_write_to_device(TEST_I2C_PORT,addr,pbuf,len+1,1000);
  free(pbuf);
  pbuf = NULL;
  return ret;
}
uint8_t I2C_read_buff(uint8_t addr,uint8_t reg,uint8_t *buf,uint8_t len)
{
  uint8_t ret;
  ret = i2c_master_write_read_device(TEST_I2C_PORT,addr,&reg,1,buf,len,1000);
  return ret;
}
uint8_t I2C_master_write_read_device(uint8_t addr,uint8_t *writeBuf,uint8_t writeLen,uint8_t *readBuf,uint8_t readLen)
{
  uint8_t ret;
  ret = i2c_master_write_read_device(TEST_I2C_PORT,addr,writeBuf,writeLen,readBuf,readLen,1000);
  return ret;
}
void Touch_Init(void)
{
  i2c_config_t conf = 
  {
    .mode = I2C_MODE_MASTER,
    .sda_io_num = EXAMPLE_PIN_NUM_TOUCH_SDA,         // Configure the GPIO of the SDA
    .scl_io_num = EXAMPLE_PIN_NUM_TOUCH_SCL,         // Configure GPIO for SCL
    .sda_pullup_en = GPIO_PULLUP_ENABLE,
    .scl_pullup_en = GPIO_PULLUP_ENABLE,
    .master = {.clk_speed = 400 * 1000,},  // fast mode: FT3168 and QMI8658 both support 400 kHz
    .clk_flags = 0,          // Optionally, use the I2C SCLK SRC FLAG * flag to select the I2C source clock
  };
  ESP_ERROR_CHECK(i2c_param_config(TEST_I2C_PORT, &conf));
  ESP_ERROR_CHECK(i2c_driver_install(TEST_I2C_PORT, conf.mode,0,0,0));
  // Ignore pulses shorter than 7 APB cycles (~90 ns) on SDA/SCL: the same filter setting
  // muse-gadget-sdk uses on this board. The FT3168 shares the bus with the IMU and RTC.
  i2c_filter_enable(TEST_I2C_PORT, 7);

  uint8_t data = 0x00;
  I2C_writr_buff(I2C_ADDR_FT3168,0x00,&data,1); //Switch to normal mode

}
#ifdef HB_TOUCH_LOG
#include <Arduino.h>
#endif

uint8_t getTouch(uint16_t *x,uint16_t *y)
{
  // One transaction: touch count (0x02) + first point (0x03..0x06). Short timeout so a
  // stuck bus can't stall the touch task for a second.
  uint8_t reg = 0x02;
  uint8_t buf[5];
  esp_err_t err = i2c_master_write_read_device(TEST_I2C_PORT, I2C_ADDR_FT3168, &reg, 1, buf, 5, pdMS_TO_TICKS(10));
  if (err != ESP_OK) {
#ifdef HB_TOUCH_LOG
    Serial.printf("[touch] %lu i2c error %d\n", (unsigned long)millis(), (int)err);
#endif
    return TOUCH_ERROR;
  }
#ifdef HB_TOUCH_LOG
  if (buf[0] & 0x0f)
    Serial.printf("[touch] %lu n=%d ev=%d id=%d x=%d y=%d\n", (unsigned long)millis(), buf[0] & 0x0f, buf[1] >> 6,
                  buf[3] >> 4, ((buf[1] & 0x0f) << 8) | buf[2], ((buf[3] & 0x0f) << 8) | buf[4]);
#endif
  if (!(buf[0] & 0x0f) || (buf[0] & 0x0f) > 2) return 0;  // FT3168 reports at most 2 points; more is garbage
  *x = (((uint16_t)buf[1] & 0x0f) << 8) | (uint16_t)buf[2];
  *y = (((uint16_t)buf[3] & 0x0f) << 8) | (uint16_t)buf[4];
  if (*x >= EXAMPLE_LCD_H_RES || *y >= EXAMPLE_LCD_V_RES) return TOUCH_ERROR;  // off the panel: noise
  return 1;
}
