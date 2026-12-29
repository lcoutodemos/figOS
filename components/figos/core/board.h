// Board contract shared by the device ports and the host simulator.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "esp_codec_dev.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_types.h"

void board_init(void);

/// What the board has (design/os/multi-size.md section 3.6): BOARD_CAP_* bits, known once board_init has run. A
/// missing part is a normal state, never an error.
enum {
    BOARD_CAP_TOUCH = 1 << 0, BOARD_CAP_TOP = 1 << 1, BOARD_CAP_BOTTOM = 1 << 2, BOARD_CAP_KNOB = 1 << 3,
    BOARD_CAP_IMU = 1 << 4, BOARD_CAP_SPEAKER = 1 << 5, BOARD_CAP_MIC = 1 << 6, BOARD_CAP_BATTERY = 1 << 7,
    BOARD_CAP_POWER_OFF = 1 << 8, BOARD_CAP_LEDS = 1 << 9, BOARD_CAP_TE = 1 << 10,
    BOARD_CAP_EMISSIVE = 1 << 11,   // black pixels are off (AMOLED); an LCD's backlight lights black too
    BOARD_CAP_RTC = 1 << 12, BOARD_CAP_VIBRATION = 1 << 13,
};
uint32_t board_caps(void);
// Sensor axes in screen order and button angles clockwise from 12 o'clock (tour and simulator).
#define WAVESHARE_IMU_AXES "-y+x+z"
#define STOPWATCH_IMU_AXES "+y-x+z"
#ifdef HOST
extern bool host_stopwatch;
#define BOARD_IS_STOPWATCH host_stopwatch
#elif defined(FIG_BOARD_STOPWATCH)
#define BOARD_IS_STOPWATCH true
#else
#define BOARD_IS_STOPWATCH false
#endif
#define BOARD_IMU_AXES (BOARD_IS_STOPWATCH ? STOPWATCH_IMU_AXES : WAVESHARE_IMU_AXES)
#define BOARD_BTN_TOP_DEG (BOARD_IS_STOPWATCH ? 225.0f : 48.0f)
#define BOARD_BTN_BOTTOM_DEG (BOARD_IS_STOPWATCH ? 135.0f : 128.0f)

/// The board's name, as Settings › About shows it.
const char *board_name(void);
/// The knob (a rotary encoder): detents turned since the last call, clockwise positive; 0 without one.
int board_knob_take(void);
/// The knob's own press (the CrowPanel's knob is also a button; the OS reads it as the top button: board_top).
bool board_knob_pressed(void);
/// The LEDs (the CrowPanel's ring of WS2812 under the glass): how many, and their colours (n × RGB, 8 bits each).
int board_led_count(void);
void board_leds(const uint8_t *rgb, int n);
/// The board's I2C bus (an i2c_master_bus_handle_t; the console's `i2c` scan)
void *board_i2c(void);
/// Wait until everything sent to the panel has gone (gfx.c's last band).
void board_lcd_sync(void);
/// The panel's QSPI clock in MHz (setting "pclk").
extern int board_pclk_mhz;

esp_lcd_panel_handle_t board_lcd(void);
esp_lcd_panel_io_handle_t board_lcd_io(void);
void board_brightness(int pct);
/// The panel asleep (dark, touch still answering) or awake.
void board_screen(bool on);

/// The panel's tearing-effect line (GPIO 13 on the Waveshare, found by probing: high for ~0.6 ms of vertical blanking at
/// the start of each refresh, every ~16.8 ms). The count of rising edges so far, and the time of the last (us).
uint32_t board_te_count(int64_t *t_rise);
/// Wait until the count reaches n (one waiter: the frame loop, woken by a task notification); false after timeout_ms
/// (the panel asleep).
bool board_te_wait(int waiter, uint32_t n, int timeout_ms);
/// The refresh period measured from the edges (us), 0 until known.
int board_te_period_us(void);

/// The AXP2101's 10 s PWR-hold power-off (REG 22H bit 1): on during boot, off once the OS runs (the PWR key is the
/// top button, the apps').
void board_pmu_longpress(bool on);
/// fig_run's first line: the PMU's 10 s power-off on, before anything else of the boot (board.c).
void board_pmu_guard(void);
/// Request software power-off from the PMU; the PWR key turns the board back on.
void board_power_off(void);

/// One finger, in pixels; false when nothing touches.
bool board_touch(int *x, int *y);

/// The top button (talk) and the bottom one, held now.
bool board_top(void);
bool board_bottom(void);

/// Acceleration in g, gravity included (the chip's axes; on only while the IMU service runs: imu.h).
bool board_accel(float *ax, float *ay, float *az);
/// Acceleration (g) and rotation (°/s), the chip's axes; false when it can't be read.
bool board_imu_read(float a[3], float g[3]);
/// Accelerometer and gyro powered on (the chip's low-pass filters on) or off (imu.c: off while no app uses them).
void board_imu_power(bool on);
bool board_imu_present(void);

/// Battery percent (-1 when unknown), whether USB power is in, and whether it's charging.
int board_battery(bool *usb, bool *charging);
/// The battery's voltage in mV (0 when unknown).
int board_battery_mv(void);

/// The screen off: the buttons' and the touch controller's lines armed as wake sources (a level interrupt each, and a
/// light-sleep wake), each calling pm.c's pm__input_isr. Returns how many were left unarmed because they're active
/// now (held), plus one while console input is being played: then the caller polls.
int board_wake_arm(void);
void board_wake_disarm(void);

esp_codec_dev_handle_t board_speaker(void);
esp_codec_dev_handle_t board_mic(void);

/// Optional retained calendar (UTC), bounded haptic pulse and external codec power switches.
#ifdef FIG_BOARD_STOPWATCH
bool board_rtc_read(time_t *t);
bool board_rtc_write(time_t t);
bool board_audio_power(bool on);
void board_amplifier(bool on);
#else
static inline bool board_rtc_read(time_t *t) { (void)t; return false; }
static inline bool board_rtc_write(time_t t) { (void)t; return false; }
static inline bool board_audio_power(bool on) { (void)on; return true; }
static inline void board_amplifier(bool on) { (void)on; }
#endif
#if defined(FIG_BOARD_STOPWATCH) || defined(HOST)
void board_vibrate(unsigned ms);
#else
static inline void board_vibrate(unsigned ms) { (void)ms; }
#endif
