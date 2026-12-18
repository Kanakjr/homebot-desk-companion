// QMI8658 accelerometer (I2C 0x6B, shares the touch bus) for raise-to-wake / face-down sleep.
#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Call after Touch_Init() (which installs the I2C driver). Returns false if the IMU isn't found.
bool imu_init(void);
// Acceleration in g. Returns false on a bus error. Call from one task only (we use the LVGL task).
bool imu_read(float *x, float *y, float *z);

#ifdef __cplusplus
}
#endif
