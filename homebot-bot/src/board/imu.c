#include "imu.h"
#include <stdint.h>
#include "driver/i2c.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define IMU_ADDR 0x6B
#define I2C_PORT I2C_NUM_0
#define REG_WHO_AM_I 0x00  // reads 0x05
#define REG_CTRL1 0x02     // 0x40: register address auto-increment
#define REG_CTRL2 0x03     // accel range | ODR
#define REG_CTRL3 0x04     // gyro range | ODR
#define REG_CTRL7 0x08     // sensor enable
#define REG_AX_L 0x35
#define ACC_4G_62HZ (0x10 | 0x07)
#define LSB_PER_G 8192.0f  // +-4 g
#define ACC_8G_500HZ (0x20 | 0x04)
#define GYR_512DPS_500HZ (0x50 | 0x04)

static bool s_ok = false;
static volatile float s_lsb = LSB_PER_G;

static esp_err_t wr(uint8_t reg, uint8_t val) {
  uint8_t buf[2] = {reg, val};
  return i2c_master_write_to_device(I2C_PORT, IMU_ADDR, buf, 2, pdMS_TO_TICKS(20));
}

static esp_err_t rd(uint8_t reg, uint8_t *buf, size_t n) {
  return i2c_master_write_read_device(I2C_PORT, IMU_ADDR, &reg, 1, buf, n, pdMS_TO_TICKS(20));
}

static bool try_init(void) {
  uint8_t id = 0;
  if (rd(REG_WHO_AM_I, &id, 1) != ESP_OK || id != 0x05) return false;
  return wr(REG_CTRL1, 0x40) == ESP_OK && wr(REG_CTRL2, ACC_4G_62HZ) == ESP_OK && wr(REG_CTRL7, 0x01) == ESP_OK;
}

bool imu_init(void) {
  // The IMU can still be booting right after power-up; give it a few tries.
  for (int i = 0; i < 5 && !(s_ok = try_init()); i++) vTaskDelay(pdMS_TO_TICKS(20));
  return s_ok;
}

bool imu_read(float *x, float *y, float *z) {
  static uint32_t retry_at = 0;
  uint8_t b[6];
  if (!s_ok) {
    // Late start: retry every ~2 s.
    uint32_t now = xTaskGetTickCount();
    if ((int32_t)(now - retry_at) < 0) return false;
    retry_at = now + pdMS_TO_TICKS(2000);
    if (!(s_ok = try_init())) return false;
  }
  if (rd(REG_AX_L, b, 6) != ESP_OK) return false;
  const float lsb = s_lsb;
  *x = (int16_t)(b[1] << 8 | b[0]) / lsb;
  *y = (int16_t)(b[3] << 8 | b[2]) / lsb;
  *z = (int16_t)(b[5] << 8 | b[4]) / lsb;
  return true;
}

bool imu_set_fast(bool on) {
  if (!s_ok) return false;
  esp_err_t e = on ? (wr(REG_CTRL2, ACC_8G_500HZ) | wr(REG_CTRL3, GYR_512DPS_500HZ) | wr(REG_CTRL7, 0x03))
                   : (wr(REG_CTRL7, 0x01) | wr(REG_CTRL2, ACC_4G_62HZ));
  s_lsb = on ? IMU_FAST_LSB_PER_G : LSB_PER_G;
  return e == ESP_OK;
}

bool imu_read_raw6(int16_t out[6]) {
  uint8_t b[12];
  if (!s_ok || rd(REG_AX_L, b, 12) != ESP_OK) return false;
  for (int i = 0; i < 6; i++) out[i] = (int16_t)(b[2 * i + 1] << 8 | b[2 * i]);
  return true;
}
