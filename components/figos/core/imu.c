// The IMU service (imu.h): one reading of the sensor a frame while any app has it started, handed to each
// subscriber at its own rate through its own one-pole low-pass; the sensor is powered off when nobody uses it.
#include "fig_os.h"
#include "imu.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "console.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "settings.h"

static const char *TAG = "imu";

#define SUBS 4
static struct {
    const struct fig_app *app;
    bool on, have;
    float period, k_cut;             // s between readings; the low-pass cutoff as 2πfc
    double next;                     // fig_now() of its next reading
    fig_imu_t v;
} subs[SUBS];
static bool powered;
static bool screenOff;                // the screen off: the chip off, whoever has it started (fig__imu_screen)
static float last[6];                // the last raw reading, screen axes (the console's `imu`)
static bool lastOk;

// The chip's axes to the screen's (imu.h: x to 3 o'clock, y to 12, z out of the glass): for each screen axis, which
// chip axis and its sign. Apps only ever see screen axes, so a tilt toward 12 o'clock is +y on every board.
// Waveshare ESP32-S3-Touch-AMOLED-1.75C: the QMI8658 sits a quarter turn from the panel. Measured by hand on the board
// 2026-10-19 (on the board, the Level bubble went 12 -> 3 and 3 -> 6 with the chip's axes taken as the screen's; standing on
// its 6 o'clock edge, 12 up, the chip reads x +1 g): screen x = -chip y, screen y = +chip x, z = +chip z ("-y+x+z").
// M5Stack's StopWatch HAL passes chip Y for right and chip X for down. figOS uses Y up.
// Setting "imu.axes" overrides the board default. tools/figos/profiles records it per device.
static int axIdx[3];
static float axSign[3];

// The inverse, from the same tables (the host harness: its scenarios give screen axes, its sensor hands chip axes, so
// the simulator goes through the board's mapping): chip[axIdx[i]] = screen[i] * axSign[i] (the signs are +-1).
void fig__imu_chip_from_screen(const float screen[3], float chip[3])
{
    for (int i = 0; i < 3; i++) chip[axIdx[i]] = screen[i] * axSign[i];
}

static void axes_load(void)
{
    char s[16] = "";
    bool valid = settings_get("imu.axes", s, sizeof s) && strlen(s) == 6;
    for (int i = 0; valid && i < 3; i++) {
        char sg = s[2 * i], ax = s[2 * i + 1];
        if ((sg != '+' && sg != '-') || ax < 'x' || ax > 'z') valid = false;
    }
    if (!valid) memcpy(s, BOARD_IMU_AXES, 7);
    for (int i = 0; i < 3; i++) { axSign[i] = s[2 * i] == '-' ? -1 : 1; axIdx[i] = s[2 * i + 1] - 'x'; }
}

// `imu inject` (the console's, for testing on the board: nobody can tilt a board on a desk from a Mac): readings the
// console sets instead of the chip's, in the screen's axes. Fixed (X Y Z, g), or a tilt of G g whose direction turns
// once every PERIOD s (the low side goes round the dial: a ball rolls round and round), or off.
static volatile int injMode;             // 0 off, 1 fixed, 2 circling
static volatile float injV[3], injG, injPeriod;
static double injT0;

static bool sample(float out[6], double now)
{
    if (injMode) {
        float v[3] = { injV[0], injV[1], injV[2] };
        if (injMode == 2) {
            float ph = (float)(now - injT0) / (injPeriod > 0.1f ? injPeriod : 0.1f) * 2 * 3.14159265f;
            v[0] = injG * cosf(ph); v[1] = injG * sinf(ph); v[2] = sqrtf(fmaxf(0, 1 - injG * injG));
        }
        for (int i = 0; i < 3; i++) { out[i] = v[i]; out[3 + i] = 0; }
        return true;
    }
    float a[3], g[3];
    if (!board_imu_read(a, g)) return false;
    for (int i = 0; i < 3; i++) { out[i] = a[axIdx[i]] * axSign[i]; out[3 + i] = g[axIdx[i]] * axSign[i]; }
    return true;
}

static void cmd_imu(const char *a0, const char *rest0)
{
    // the board's console splits off the first word; the host harness hands the whole line: read either the same way
    char line[64], a[12] = "";
    snprintf(line, sizeof line, "%s %s", a0 ? a0 : "", rest0 ? rest0 : "");
    int used = 0;
    sscanf(line, " %11s %n", a, &used);
    const char *rest = line + used;
    if (!strcmp(a, "inject")) {
        // imu inject X Y Z | imu inject circle G PERIOD | imu inject off
        float x, y, z;
        char w[12] = "";
        if (sscanf(rest, "%11s", w) == 1 && !strcmp(w, "off")) injMode = 0;
        else if (!strcmp(w, "circle") && sscanf(rest, "%*s %f %f", &x, &y) == 2) {
            extern double fig_now(void);
            injG = fminf(fabsf(x), 1); injPeriod = y; injT0 = fig_now(); injMode = 2;
        } else if (sscanf(rest, "%f %f %f", &x, &y, &z) == 3) { injV[0] = x; injV[1] = y; injV[2] = z; injMode = 1; }
        else { printf("@ERR imu inject X Y Z | circle G PERIOD | off\n"); return; }
        printf("@OK imu inject %s\n", injMode == 0 ? "off" : injMode == 1 ? "fixed" : "circle");
        return;
    }
    if (!powered || !lastOk) {
        float v[6];
        if (!powered) { board_imu_power(true); vTaskDelay(pdMS_TO_TICKS(150)); }
        lastOk = sample(v, 0);
        if (!powered) board_imu_power(false);
        if (!lastOk) { printf("@ERR imu no sample\n"); return; }
        memcpy(last, v, sizeof v);
    }
    printf("@OK imu %s a %.3f %.3f %.3f g %.1f %.1f %.1f subscribers %d%s\n", powered ? "on" : "off", last[0], last[1], last[2],
           last[3], last[4], last[5], (int)(subs[0].on + subs[1].on + subs[2].on + subs[3].on), injMode ? " (injected)" : "");
}

static void power(bool on)
{
    if (on == powered) return;
    powered = on;
    if (!screenOff) board_imu_power(on);
    ESP_LOGI(TAG, "sensor %s", on ? "on" : "off");
}

/// The screen off: the chip off too, whoever has it started (an app that keeps it past on_lock reads nothing until the
/// screen is on again); on: back as it was.
void fig__imu_screen(bool on)
{
    if (screenOff == !on) return;
    screenOff = !on;
    if (!powered) return;
    board_imu_power(on);
    for (int i = 0; i < SUBS; i++) subs[i].have = false;      // (the first reading after it wakes is taken as it is)
    ESP_LOGI(TAG, "sensor %s with the screen", on ? "on" : "off");
}

bool fig_imu_present(void) { return board_imu_present(); }

void fig__imu_init(void) { axes_load(); fig_console_add("imu", cmd_imu); }

int fig_imu_start(const struct fig_app *app, float hz, float cutoff_hz)
{
    if (!board_imu_present()) return FIG_ERR_UNSUPPORTED;
    if (hz < 1) hz = 1;
    if (hz > 60) hz = 60;
    for (int i = 0; i < SUBS; i++) {
        if (subs[i].on) continue;
        memset(&subs[i], 0, sizeof subs[i]);
        subs[i].app = app; subs[i].on = true;
        subs[i].period = 1.0f / hz;
        subs[i].k_cut = cutoff_hz > 0 ? 2 * 3.14159265f * cutoff_hz : 0;
        power(true);
        return i;
    }
    return FIG_ERR_BUSY;
}

void fig_imu_stop(int h)
{
    if (h < 0 || h >= SUBS || !subs[h].on) return;
    subs[h].on = false;
    for (int i = 0; i < SUBS; i++) if (subs[i].on) return;
    power(false);
    lastOk = false;
}

bool fig_imu_get(int h, fig_imu_t *out)
{
    if (h < 0 || h >= SUBS || !subs[h].on || !subs[h].have) return false;
    *out = subs[h].v;
    return true;
}

void fig_imu_tilt(const fig_imu_t *m, float *pitch, float *roll)
{
    const float d = 180 / 3.14159265f;
    if (pitch) *pitch = atan2f(m->ay, sqrtf(m->ax * m->ax + m->az * m->az)) * d;
    if (roll) *roll = atan2f(m->ax, sqrtf(m->ay * m->ay + m->az * m->az)) * d;
}

void fig__imu_frame(double now)
{
    if (!powered || screenOff) return;
    bool due = false;
    for (int i = 0; i < SUBS; i++) if (subs[i].on && now >= subs[i].next) due = true;
    if (!due) return;
    float v[6];
    if (!sample(v, now)) return;
    if (v[0] * v[0] + v[1] * v[1] + v[2] * v[2] < 0.01f) return;   // the sensor just woke: no data yet (all zeros)
    memcpy(last, v, sizeof v); lastOk = true;
    for (int i = 0; i < SUBS; i++) {
        if (!subs[i].on || now < subs[i].next) continue;
        float dt = subs[i].have ? (float)(now - subs[i].v.t) : 0;
        // one pole: y += (x − y)·(1 − e^(−2πfc·dt)); the first reading is taken as it is
        float k = !subs[i].have || subs[i].k_cut <= 0 ? 1 : 1 - expf(-subs[i].k_cut * dt);
        float *y = &subs[i].v.ax;
        for (int j = 0; j < 6; j++) y[j] += (v[j] - y[j]) * k;
        subs[i].v.t = now;
        subs[i].have = true;
        subs[i].next = now + subs[i].period - 0.004;   // (a frame's jitter shouldn't skip one)
    }
}
