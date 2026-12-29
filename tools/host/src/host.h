// The host harness's own interfaces (rtos.c, board_host.c, png.c, host.c). Apps' extensions: host_ext.h.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"

// rtos.c
void host_rtos_init(void);
void host_task_start(TaskFunction_t fn, const char *name, int prio, void *arg);
void host_sleep_until(double t);
double host_now(void);
void host_seed(uint64_t s);
size_t host_heap_used(bool psram);
size_t host_heap_live(bool psram);
size_t host_heap_peak(bool psram);
void host_heap_peak_reset(void);
extern int host_realtime;                        // the clock follows the Mac's (the simulator)
extern int host_verbose, host_errors;
#define HOST_LOG_RING 256
#define HOST_LOG_LINE 200
extern char host_log_ring[HOST_LOG_RING][HOST_LOG_LINE];   // the last firmware log lines (host_log_n of them in all)
extern int host_log_n;

// board_host.c: the panel (what the CO5300 would show: RGB565, as sent) and the board's inputs
extern uint16_t host_panel[];                    // FIG_W × FIG_H, native RGB565
extern int host_panel_bands, host_panel_px;      // bands and pixels sent since the counters were reset
extern struct host_in {
    bool down;
    float x0, y0, x1, y1;                        // a touch moving from (x0, y0) to (x1, y1) between t0 and t1 (pixels)
    double t0, t1;
    bool top, bottom;
    float ax, ay, az;
    bool finger;                                 // `finger on`: a fingertip, not a mouse point (board_host.c board_touch)
    int knob;                                    // detents turned and not yet read (board_knob_take; `knob +3`)
    bool knob_down;                              // the knob pressed (`knob press`; the CrowPanel's top button)
    int knob_turns;                              // detents turned so far, ever (the idle budget: a turn is input)
} host_in;
extern uint32_t host_caps;                       // board_caps(): the profile's "caps" (all of the 466 board's without one)
extern uint8_t host_leds[3 * 16];                // board_leds(): what the LEDs show now (RGB), host_led_n of them
extern int host_led_n;
// leds_view.c: the LEDs drawn as glows under the glass (the window; shots with `leds on` / --leds)
bool host_leds_shown(void);                      // the board has LEDs (caps "leds", "leds": {"count": N})
int host_leds_margin(float R);                   // the margin round the panel that holds them, for a glass of radius R (0: none)
void host_leds_paint(uint8_t *rgb, uint32_t *argb, int W, int H, float cx, float cy, float R);
int host_leds_lit(void);                         // how many are lit now
extern int host_vibrations;                     // nonzero motor pulses since boot
extern int host_sfx_total;            // fig_sfx calls that would sound, and their names in order
extern char host_sfx_log[];
void host_sfx(int kind);
void host_console(const char *cmd, const char *a);   // an app's console command (fig_console_add), as the board's console runs it
extern int host_battery;
extern bool host_usb, host_charging;
extern float host_level;
void host_settings_load(const char *path);       // settings in a key=value file (the simulator's NVS)

// probe.c: what app code draws each frame (its translucent area: the "full-screen alpha" check)
extern double probe_area, probe_alpha_area;
extern int probe_framebuffer_calls;

// png.c
bool png_write_rgb(const char *path, const uint8_t *rgb, int w, int h);
uint8_t *png_read_rgb(const char *path, int *w, int *h);
void host_panel_rgb(uint8_t *out);               // the panel as RGB888 (565 expanded)

// host.c, for the simulator (sim.c)
/// One command of the scenario language (plus info, log N, budgets), run now; the reply starts "ok" or "err".
int host_command(const char *line, char *reply, size_t n);
extern void (*host_pump)(void);                  // called while a command waits (the window stays live)
/// The last frame's estimate on the device, the profile's budget, the screen on top, and the profile's shape.
void host_frame_info(float *est_ms, float *budget_ms, const char **screen, int *frames);
bool host_on_glass(int x, int y);

// rtos.c: task stacks (the size asked for × FIGOS_HOST_STACK_SCALE, a guard page under each) and the task watchdog
int host_stack_report(FILE *f, bool print);      // prints the tasks over (all with -v); returns how many are over
double host_stack_scale(void);
bool host_on_driver(void);                       // the scenario driver runs now (between frames)
void host_wdt_where(const char *(*fn)(void));    // where the frame loop is, for the watchdog's message (os.c)
