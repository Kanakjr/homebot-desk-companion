// Raw IMU stream over USB serial, for recording and designing tap / knock gestures
// (tools/gestures/recorder.py). Send "imu on" / "imu off" on the serial port.
// Lines: "I,<t_us>,<ax>,<ay>,<az>,<gx>,<gy>,<gz>" raw counts at ~500 Hz
// (accel 4096 LSB/g, gyro 64 LSB/dps; IMU_FAST_* in board/imu.h). Off by default; stops itself after 10 min.
#pragma once

void imu_stream_cmd(const char *line);  // handles "imu ..." lines, ignores the rest
bool imu_stream_active();
