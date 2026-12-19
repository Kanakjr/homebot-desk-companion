// Raw IMU stream. See imu_stream.h.
#include "imu_stream.h"
#include <Arduino.h>
#include "board/imu.h"

#define STREAM_MAX_MS (10 * 60 * 1000)

static volatile bool s_on;
static TaskHandle_t s_task;

static void stream_task(void *) {
  char line[72];
  int16_t v[6];
  const uint32_t started = millis();
  TickType_t wake = xTaskGetTickCount();
  uint32_t n = 0, errs = 0;
  while (s_on && millis() - started < STREAM_MAX_MS) {
    if (imu_read_raw6(v)) {
      const int len = snprintf(line, sizeof line, "I,%lu,%d,%d,%d,%d,%d,%d\n", (unsigned long)micros(), v[0], v[1],
                               v[2], v[3], v[4], v[5]);
      Serial.write((const uint8_t *)line, len);
      n++;
    } else {
      errs++;
    }
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(2));  // 500 Hz, the IMU's output rate in fast mode
  }
  imu_set_fast(false);
  Serial.printf("[imu] stream off: %lu samples, %lu bus errors\n", (unsigned long)n, (unsigned long)errs);
  s_on = false;
  s_task = nullptr;
  vTaskDelete(nullptr);
}

void imu_stream_cmd(const char *line) {
  if (strncmp(line, "imu", 3)) return;
  const char *arg = line + 3;
  while (*arg == ' ') arg++;
  if (!strncmp(arg, "on", 2)) {
    if (s_on) return;
    if (!imu_set_fast(true)) {
      Serial.println("[imu] stream: IMU not ready");
      return;
    }
    s_on = true;
    Serial.println("[imu] stream on: I,t_us,ax,ay,az,gx,gy,gz (4096 LSB/g, 64 LSB/dps)");
    xTaskCreatePinnedToCore(stream_task, "imu_stream", 4096, nullptr, 4, &s_task, 0);
  } else if (!strncmp(arg, "off", 3)) {
    s_on = false;
  } else {
    Serial.printf("[imu] %s\n", s_on ? "streaming" : "idle (send \"imu on\")");
  }
}

bool imu_stream_active() { return s_on; }
