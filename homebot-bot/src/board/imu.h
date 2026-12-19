// QMI8658 accelerometer (I2C 0x6B, shares the touch bus) for raise-to-wake / face-down sleep.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Call after Touch_Init() (which installs the I2C driver). Returns false if the IMU isn't found.
bool imu_init(void);
// Acceleration in g. Returns false on a bus error. Call from one task only (we use the LVGL task).
bool imu_read(float *x, float *y, float *z);

// Fast mode for gesture recording: accel +-8 g at 500 Hz plus gyro +-512 dps at 500 Hz.
// imu_read keeps returning g in either mode. Off = the normal low-power accel-only 62 Hz.
bool imu_set_fast(bool on);
// Raw counts (accel then gyro) in fast mode; false on a bus error.
bool imu_read_raw6(int16_t out[6]);
#define IMU_FAST_LSB_PER_G 4096.0f
#define IMU_FAST_LSB_PER_DPS 64.0f

#ifdef __cplusplus
}
#endif
