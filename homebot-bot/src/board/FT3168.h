#ifndef FT3168_H
#define FT3168_H
#include "driver/i2c.h"

#ifdef __cplusplus
extern "C" {
#endif 

void Touch_Init(void);

// 0 = no touch, 1 = touch at x, y, TOUCH_ERROR = I2C error or a garbage report (keep the
// previous state: an error mid-touch must not look like a lift).
#define TOUCH_ERROR 2
uint8_t getTouch(uint16_t *x,uint16_t *y);
#ifdef __cplusplus
}
#endif
#endif