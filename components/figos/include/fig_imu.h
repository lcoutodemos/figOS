// The IMU service reports acceleration and rotation for apps, at the rate each asks for, low-pass
// filtered, in the screen's axes. The sensor is powered only while an app has it started: start it when a screen that
// needs it opens, stop it when it leaves (and in on_lock), so it's off when unused.
//
//   static int imu = -1;
//   enter:  imu = fig_imu_start(&LEVEL_APP, 30, 4);        // 30 readings a second, a 4 Hz low-pass
//   step:   fig_imu_t m; if (fig_imu_get(imu, &m)) { … m.ax, m.ay, m.az … }
//   leave:  fig_imu_stop(imu); imu = -1;
//
// Axes (Android's): x toward 3 o'clock, y toward 12 o'clock, z out of the glass toward you. Lying face up on a table
// the device reads az ≈ +1 g (the table pushes up); tipped so 3 o'clock points down, ax ≈ −1 g. Rotation is right-handed
// about the same axes, °/s. Readings are taken on the frame loop (about 60 a second on the board, 30 in the simulator),
// so a rate above that is clamped to it. Calibration (an app's own "set zero") is the app's: keep an offset.
//
// The simulator's sensor is set by the scenario words `accel X Y Z` (screen axes, g), `tilt G` and `shake`.
#pragma once
#include <stdbool.h>

struct fig_app;

typedef struct {
    float ax, ay, az;                    // g, gravity included, filtered
    float gx, gy, gz;                    // °/s, filtered
    double t;                            // fig_now() of the last reading
} fig_imu_t;

/// Starts readings for an app: hz readings a second (1…60), filtered with a one-pole low-pass at cutoff_hz (0: none).
/// Returns a handle (≥ 0), or FIG_ERR_UNSUPPORTED (no sensor), FIG_ERR_BUSY (four subscribers already).
int fig_imu_start(const struct fig_app *app, float hz, float cutoff_hz);
/// Stops them (a stale or −1 handle does nothing); the sensor powers off with the last one.
void fig_imu_stop(int handle);
/// The latest filtered reading; false until the first one (or for a stopped handle).
bool fig_imu_get(int handle, fig_imu_t *out);
/// The board has the sensor.
bool fig_imu_present(void);
/// Tilt from a reading's gravity: pitch (12 o'clock up: +) and roll (3 o'clock up: +), degrees, −180…180.
void fig_imu_tilt(const fig_imu_t *m, float *pitch_deg, float *roll_deg);

