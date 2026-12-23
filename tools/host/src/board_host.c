// The board, Wi-Fi, audio, settings and console as the host harness plays them: the panel is a buffer the firmware's
// own RGB565 bands land in; touch, buttons and motion come from the scenario (host.c). An app's own services (its own
// network client) are played by its host extension (host_ext.h).
#include "logring.h"
#include <stdlib.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "audio.h"
#include "board.h"
#include "console.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "gfx.h"
#include "host.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "net.h"
#include "settings.h"

uint16_t host_panel[FIG_W * FIG_H];
int host_panel_bands, host_panel_px;
struct host_in host_in = { .az = 1 };

static struct host_panel { int dummy; } the_panel;
static struct host_panel_io { int dummy; } the_io;

esp_err_t esp_lcd_panel_draw_bitmap(esp_lcd_panel_handle_t p, int x0, int y0, int x1, int y1, const void *data)
{
    (void)p;
    if (x0 < 0 || y0 < 0 || x1 > FIG_W || y1 > FIG_H || x0 >= x1 || y0 >= y1) {
        fprintf(stderr, "host: draw_bitmap outside the panel: %d,%d %d,%d\n", x0, y0, x1, y1);
        return ESP_FAIL;
    }
    const uint16_t *s = data;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++, s++) host_panel[y * FIG_W + x] = (uint16_t)((*s >> 8) | (*s << 8));   // bytes swapped on the wire
    host_panel_bands++;
    host_panel_px += (x1 - x0) * (y1 - y0);
    return ESP_OK;
}

esp_err_t esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t io, int cmd, const void *param, size_t size)
{
    (void)io; (void)cmd; (void)param; (void)size;
    return ESP_OK;
}

// core/qspi_io.c's counters (gfx.c's frame log reads them; the panel link isn't compiled here)
int64_t qspi_us_issue, qspi_us_wait;

// ----- board.h -----
int board_pclk_mhz = 40;
void board_init(void) {}
esp_lcd_panel_handle_t board_lcd(void) { return &the_panel; }
esp_lcd_panel_io_handle_t board_lcd_io(void) { return &the_io; }
int host_brightness = 100;               // (shots are darkened by it: the screen-off timer's dim shows)
void board_brightness(int pct) { host_brightness = pct; }
void board_screen(bool on) { if (!on) memset(host_panel, 0, sizeof(uint16_t) * FIG_W * FIG_H); }   // asleep: dark
void board_pmu_longpress(bool on) { (void)on; }
void board_pmu_guard(void) {}
void board_power_off(void) { fprintf(stderr, "host: board_power_off() at t=%.3f (on the board: everything off)\n", host_now()); }
// A finger (`finger on` in a scenario, --sim-opt finger in the window): a contact patch, not a point. The controller
// reports the patch's centroid, which can't come within FINGER_RIM px of the glass's edge (the patch is cut by the
// bezel: a point past it reads at that radius), with a little jitter (±FINGER_JITTER px, from a random stream of its
// own so the apps' esp_random stays as it was). Both are estimates until the board's edges are traced (the profile's
// unverified.touch_edges). The touch is read once a frame, as on the board: with --pace at the board's 59.4, 29.7 or
// 19.8 Hz, otherwise 30 Hz.
#define FINGER_RIM 16.0f
#define FINGER_JITTER 1.5f
static uint32_t frng = 0x2545F491u;
static float jitter(void) { frng ^= frng << 13; frng ^= frng >> 17; frng ^= frng << 5; return ((frng & 0xFFFF) / 65535.0f * 2 - 1) * FINGER_JITTER; }
bool board_touch(int *x, int *y)
{
    if (!host_in.down) return false;
    double t = host_now();
    float k = host_in.t1 > host_in.t0 ? (float)((t - host_in.t0) / (host_in.t1 - host_in.t0)) : 1;
    k = k < 0 ? 0 : k > 1 ? 1 : k;
    float fx = host_in.x0 + (host_in.x1 - host_in.x0) * k, fy = host_in.y0 + (host_in.y1 - host_in.y0) * k;
    if (host_in.finger) {
        fx += jitter(); fy += jitter();
        float dx = fx - FIG_REF_C, dy = fy - FIG_REF_C, r = sqrtf(dx * dx + dy * dy), rmax = FIG_REF_C - FINGER_RIM;
        if (r > rmax) { fx = FIG_REF_C + dx * rmax / r; fy = FIG_REF_C + dy * rmax / r; }
    }
#if FIG_W != FIG_REF_W
    // scenarios and the window give the 466 reference space (fig_gfx.h); the touch chip gives panel pixels: the pixel
    // whose centre is nearest (the OS maps it back to the reference space)
    fx = (fx + 0.5f) * FIG_REF_K - 0.5f; fy = (fy + 0.5f) * FIG_REF_K - 0.5f;
#endif
    *x = (int)lroundf(fx);
    *y = (int)lroundf(fy);
    return true;
}
#if FIG_W == 240
// the 240 build's default device is the CrowPanel (its profile says the same: --profile crowpanel-1.28.json)
uint32_t host_caps = BOARD_CAP_TOUCH | BOARD_CAP_KNOB | BOARD_CAP_LEDS | BOARD_CAP_BOTTOM;
int host_led_n = 5;
#elif FIG_W == 390
uint32_t host_caps = BOARD_CAP_TOUCH | BOARD_CAP_KNOB | BOARD_CAP_EMISSIVE;
int host_led_n;
#else
uint32_t host_caps = BOARD_CAP_TOUCH | BOARD_CAP_TOP | BOARD_CAP_BOTTOM | BOARD_CAP_IMU | BOARD_CAP_SPEAKER | BOARD_CAP_MIC |
                     BOARD_CAP_BATTERY | BOARD_CAP_POWER_OFF | BOARD_CAP_TE | BOARD_CAP_EMISSIVE;
int host_led_n;
#endif
uint8_t host_leds[3 * 16];
uint32_t board_caps(void) { return host_caps; }
const char *board_name(void)
{
#if FIG_W == 390
    return "LILYGO T-Encoder Pro";
#else
    return host_caps & BOARD_CAP_KNOB ? "Elecrow CrowPanel 1.28\" Rotary Display" : "Waveshare ESP32-S3 Touch AMOLED 1.75\"";
#endif
}
int board_knob_take(void) { int n = host_in.knob; host_in.knob = 0; return n; }
bool board_knob_pressed(void) { return host_in.knob_down; }
int board_led_count(void) { return host_caps & BOARD_CAP_LEDS ? host_led_n : 0; }
void board_leds(const uint8_t *rgb, int n)
{
    if (n > host_led_n) n = host_led_n;
    if (n > 0) memcpy(host_leds, rgb, 3 * n);
}
void board_lcd_sync(void) {}
// the CrowPanel's knob press is its top button (the OS's input map: design/os/multi-size.md D2)
bool board_top(void) { return host_in.top || host_in.knob_down; }
bool board_bottom(void) { return (host_caps & BOARD_CAP_BOTTOM) && host_in.bottom; }
bool board_accel(float *ax, float *ay, float *az) { *ax = host_in.ax; *ay = host_in.ay; *az = host_in.az; return true; }
// the IMU service's sensor (core/imu.c): the chip's axes, from the screen-axis readings the scenarios give (accel /
// tilt / shake), through the inverse of imu.c's own mapping: the simulator goes through the board's mapping and
// scenarios stay in screen axes
bool board_imu_read(float a[3], float g[3])
{
    extern void fig__imu_chip_from_screen(const float screen[3], float chip[3]);
    const float s[3] = { host_in.ax, host_in.ay, host_in.az };
    fig__imu_chip_from_screen(s, a);
    g[0] = g[1] = g[2] = 0;
    return true;
}
void board_imu_power(bool on) { (void)on; }
bool board_imu_present(void) { return host_caps & BOARD_CAP_IMU; }
int host_battery = 82; bool host_usb = false, host_charging = false;
int board_battery(bool *usb, bool *charging) { if (usb) *usb = host_usb; if (charging) *charging = host_charging; return host_battery; }
int board_battery_mv(void) { return 3700 + host_battery * 5; }
int board_wake_arm(void) { return 0; }
void *board_i2c(void) { return NULL; }
void board_wake_disarm(void) {}

// ----- the power service (core/pm.h) on the Mac: no locks, sleep or radio. The frame loop's wait with the screen off
// polls on the fake clock every 30 ms at most (as the board's loop did before it slept), so a scenario's tap or
// button, and its `open`/`home`, are seen without a kick; what runs while it's off (on_frame only when due, API 1.17)
// is the board's. -----
#include "pm.h"
void pm_init(void) {}
bool pm_enabled(void) { return true; }
void pm_screen(bool on) { (void)on; }
void pm_busy(pm_busy_t what, bool on) { (void)what; (void)on; }
bool pm_awake(void) { return true; }
void pm_kick(void) {}
bool pm_wait(int ms) { vTaskDelay(pdMS_TO_TICKS(ms < 0 || ms > 30 ? 30 : ms > 0 ? ms : 1)); return false; }
int64_t pm_woken_at(void) { return 0; }
void pm_sleep_stats(int64_t *us, uint32_t *n) { if (us) *us = 0; if (n) *n = 0; }
void pm_log(char what, float a, float b) { (void)what; (void)a; (void)b; }
int64_t pm_log_due(void) { return INT64_MAX; }
esp_codec_dev_handle_t board_speaker(void) { return NULL; }
esp_codec_dev_handle_t board_mic(void) { return NULL; }

float host_level = -1;
// ----- audio.h: recording gives back a made-up clip as long as it ran (a tone at the `voice` level); nothing plays -----
static bool recording;
static int16_t *clip;
static double rec_t0;
extern double fig_now(void);
void audio_init(void) {}
void audio_volume(int pct) { (void)pct; }
void audio_rec_start(bool chime) { if (chime) host_sfx(FIG_SFX_START); recording = true; rec_t0 = fig_now(); }
const int16_t *audio_rec_stop(size_t *n)
{
    *n = 0;
    if (!recording) return clip;
    recording = false;
    size_t k = (size_t)((fig_now() - rec_t0) * 16000);
    if (k > 16000 * 30) k = 16000 * 30;
    if (!clip) clip = malloc(16000 * 30 * sizeof *clip);
    if (!clip) return NULL;
    // FIGOS_SIM_MIC_WAV=clip.wav (16 kHz mono 16-bit PCM): what the microphone hears instead, whatever the length held
    const char *mw = getenv("FIGOS_SIM_MIC_WAV");
    FILE *wf = mw && *mw ? fopen(mw, "rb") : NULL;
    if (wf) {
        fseek(wf, 44, SEEK_SET);
        size_t got = fread(clip, sizeof *clip, 16000 * 30, wf);
        fclose(wf);
        *n = got;
        return clip;
    }
    // words a quarter second long with near-silence between (voice activity hears speech); `voice 0`: the room alone
    float amp = host_level > 0 ? host_level * 8000 : host_level == 0 ? 20 : 2000;
    for (size_t i = 0; i < k; i++) clip[i] = (int16_t)(amp * ((i / 36) % 2 ? 1 : -1) * ((i / 4000) % 2 ? 1.0f : 0.05f));
    *n = k;
    return clip;
}
bool audio_recording(void) { return recording; }
void audio_play(const int16_t *s, size_t n) { (void)s; (void)n; }
void audio_play_end(void) {}
float audio_level(void) { return host_level; }
bool audio_speaking(void) { return false; }
void audio_tone(void) {}
int host_sfx_total;
char host_sfx_log[512];
void host_sfx(int kind)
{
    static const char *n[] = { "click", "start", "success", "failure", "armed", "notify", "alarm" };
    host_sfx_total++;
    size_t l = strlen(host_sfx_log);
    if (l < sizeof host_sfx_log - 16) snprintf(host_sfx_log + l, sizeof host_sfx_log - l, "%s%s", l ? " " : "", kind >= 0 && kind < 7 ? n[kind] : "?");
}
void fig_sfx(fig_sfx_t kind) { extern void fig__leds_sfx(int k); fig__leds_sfx(kind); if (!recording) host_sfx(kind); }
void fig_sfx_gain(fig_sfx_t kind, float gain) { (void)gain; extern void fig__leds_sfx(int k); fig__leds_sfx(kind); if (!recording) host_sfx(kind); }

// ----- settings.h, console.h -----
// (net.h: src/net_host.c)
bool settings_init(void) { return true; }
const char *settings_failure(void) { return ""; }
void settings_namespace(const char *ns) { (void)ns; }
// settings: kept in memory for the run (ssid set so quick settings show a network)
// (tour.done: the gesture tour isn't run at the start of every scenario; the scenario word "tour" starts it)
#define NKV 64
static struct { char k[32], v[64]; } kv[NKV] = { { "ssid", "Home-5G" }, { "tour.done", "1" } };
bool settings_get(const char *key, char *out, size_t n)
{
    for (int i = 0; i < NKV; i++) if (kv[i].k[0] && !strcmp(kv[i].k, key)) { snprintf(out, n, "%s", kv[i].v); return out[0] != 0; }
    if (n) out[0] = 0;
    return false;
}
// The simulator keeps them in a file (host_settings_file: key=value lines, NVS's stand-in), read at start and
// written on every set; the tests keep them in memory only.
const char *host_settings_file;
static void settings_save(void)
{
    if (!host_settings_file) return;
    FILE *f = fopen(host_settings_file, "w");
    if (!f) return;
    for (int i = 0; i < NKV; i++) if (kv[i].k[0]) fprintf(f, "%s=%s\n", kv[i].k, kv[i].v);
    fclose(f);
}
static void settings_put(const char *key, const char *value)
{
    int f = -1;
    for (int i = 0; i < NKV; i++) { if (kv[i].k[0] && !strcmp(kv[i].k, key)) { f = i; break; } if (!kv[i].k[0] && f < 0) f = i; }
    if (f < 0) return;
    snprintf(kv[f].k, sizeof kv[f].k, "%s", key); snprintf(kv[f].v, sizeof kv[f].v, "%s", value ? value : "");
}
static char secFile[600];
static void secret_load(void);
void host_settings_load(const char *path)
{
    host_settings_file = path;
    // the secret store sits beside it
    snprintf(secFile, sizeof secFile, "%s", path);
    char *sl = strrchr(secFile, '/');
#ifdef _WIN32
    char *bs = strrchr(secFile, '\\');               // (Windows paths: C:\Users\…\nvs.txt, never the current folder)
    if (bs && (!sl || bs > sl)) sl = bs;
#endif
    snprintf(sl ? sl + 1 : secFile, sizeof secFile - (size_t)(sl ? sl + 1 - secFile : 0), "secret.txt");
    secret_load();
    FILE *f = fopen(path, "r");
    if (!f) { settings_save(); return; }
    char line[128];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '='), *nl = strpbrk(line, "\r\n");
        if (nl) *nl = 0;
        if (!eq) continue;
        *eq = 0;
        settings_put(line, eq + 1);
    }
    fclose(f);
}
bool settings_set(const char *key, const char *value) { if (value && *value) logring_secret_setting(key, value); settings_put(key, value); settings_save(); return true; }
bool settings_get_in(const char *ns, const char *key, char *out, size_t n) { char k[32]; snprintf(k, sizeof k, "%s/%s", ns, key); return settings_get(k, out, n); }
bool settings_set_in(const char *ns, const char *key, const char *value) { char k[32]; snprintf(k, sizeof k, "%s/%s", ns, key); return settings_set(k, value); }
bool settings_erase_apps(void)
{
    for (int i = 0; i < NKV; i++) if (!strncmp(kv[i].k, "a.", 2)) kv[i].k[0] = kv[i].v[0] = 0;
    settings_save();
    return true;
}
int settings_keys(void (*each)(const char *key, void *ctx), void *ctx)
{
    int n = 0;
    for (int i = 0; i < NKV; i++) if (kv[i].k[0] && kv[i].v[0]) { if (each) each(kv[i].k, ctx); n++; }
    return n;
}
bool settings_erase_namespace(const char *ns)
{
    size_t l = strlen(ns);
    for (int i = 0; i < NKV; i++) if (!strncmp(kv[i].k, ns, l) && kv[i].k[l] == '/') kv[i].k[0] = kv[i].v[0] = 0;
    settings_save();
    return true;
}
int settings_count_namespace(const char *ns)
{
    size_t l = strlen(ns);
    int n = 0;
    for (int i = 0; i < NKV; i++) n += kv[i].k[0] && kv[i].v[0] && !strncmp(kv[i].k, ns, l) && kv[i].k[l] == '/';
    return n;
}
void settings_close(void) {}

// ----- secret.h: the system's secret store, in memory for the tests; in the simulator a file next to the settings
// (secret.txt, 0600: key=hex lines), so `figos sim --link` keeps its identity and pairings -----
#include <sys/stat.h>
#include "secret.h"
static struct { char k[16]; uint8_t v[1200]; int n; } sec[24];
static void secret_save(void)
{
    if (!secFile[0]) return;
    FILE *f = fopen(secFile, "w");
    if (!f) return;
    chmod(secFile, 0600);
    for (int i = 0; i < 24; i++) {
        if (!sec[i].k[0]) continue;
        fprintf(f, "%s=", sec[i].k);
        for (int j = 0; j < sec[i].n; j++) fprintf(f, "%02x", sec[i].v[j]);
        fprintf(f, "\n");
    }
    fclose(f);
}
static void secret_load(void)
{
    FILE *f = fopen(secFile, "r");
    if (!f) return;
    static char line[2600];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        for (int i = 0; i < 24; i++) {
            if (sec[i].k[0]) continue;
            snprintf(sec[i].k, sizeof sec[i].k, "%s", line);
            int n = 0; unsigned b;
            for (const char *h = eq + 1; n < (int)sizeof sec[i].v && sscanf(h, "%2x", &b) == 1; h += 2) sec[i].v[n++] = (uint8_t)b;
            sec[i].n = n;
            break;
        }
    }
    fclose(f);
}
int secret_get(const char *key, void *buf, size_t cap)
{
    for (int i = 0; i < 24; i++) if (sec[i].k[0] && !strcmp(sec[i].k, key)) { if ((size_t)sec[i].n > cap) return -1; memcpy(buf, sec[i].v, (size_t)sec[i].n); return sec[i].n; }
    return -1;
}
bool secret_set(const char *key, const void *buf, size_t n)
{
    if (n > sizeof sec[0].v) return false;
    int f = -1;
    for (int i = 0; i < 24; i++) { if (sec[i].k[0] && !strcmp(sec[i].k, key)) { f = i; break; } if (!sec[i].k[0] && f < 0) f = i; }
    if (f < 0) return false;
    snprintf(sec[f].k, sizeof sec[f].k, "%s", key);
    memcpy(sec[f].v, buf, n); sec[f].n = (int)n;
    secret_save();
    return true;
}
bool secret_erase(const char *key)
{
    for (int i = 0; i < 24; i++) if (sec[i].k[0] && !strcmp(sec[i].k, key)) { memset(&sec[i], 0, sizeof sec[i]); secret_save(); }
    return true;
}
volatile bool console_want_shot;
volatile bool console_poked;
volatile int console_want_rows[2];
volatile bool console_want_tone;
// The console runs on a task of its own, as on the board (core/console.c: "console", 6 KB, priority 3): a scenario's
// `console CMD ARGS` hands the line to it and waits until the command returns, so a command that changes screens itself
// (not through the frame loop) is caught (nav.c: the run stops). Before the OS starts it, a command runs on the caller.
static QueueHandle_t conQ;
static SemaphoreHandle_t conDone;
static struct { char cmd[64]; char a[960]; } conReq;
static void con_run(const char *cmd, const char *a);
static void con_task(void *arg)
{
    (void)arg;
    for (;;) {
        int one;
        xQueueReceive(conQ, &one, portMAX_DELAY);
        con_run(conReq.cmd, conReq.a);
        xSemaphoreGive(conDone);
    }
}
void console_start(void)
{
    conQ = xQueueCreate(1, sizeof(int));
    conDone = xSemaphoreCreateBinary();
    xTaskCreate(con_task, "console", 6144, NULL, 3, NULL);
}
static struct { const char *name; fig_console_fn fn; } cons[40];
static int ncons;
void fig_console_add(const char *name, fig_console_fn fn) { if (ncons < 40) { cons[ncons].name = name; cons[ncons].fn = fn; ncons++; } }
static const char *hsecrets[8] = { "pass" };
static int nhsecrets = 1;
void console_secret(const char *key) { if (nhsecrets < 8) hsecrets[nhsecrets++] = key; char v[100]; if (settings_get(key, v, sizeof v)) logring_secret_value(v); }
int console_secret_count(void) { return nhsecrets; }
const char *console_secret_at(int i) { return i >= 0 && i < nhsecrets ? hsecrets[i] : NULL; }
static void con_run(const char *cmd, const char *a) { for (int i = 0; i < ncons; i++) if (!strcmp(cons[i].name, cmd)) cons[i].fn(a, NULL); }
void host_console(const char *cmd, const char *a)
{
    if (!conQ) { con_run(cmd, a); return; }
    snprintf(conReq.cmd, sizeof conReq.cmd, "%s", cmd);
    snprintf(conReq.a, sizeof conReq.a, "%s", a ? a : "");
    int one = 1;
    xQueueSend(conQ, &one, portMAX_DELAY);       // the console task (priority 3) runs it now: the firmware's other tasks wait
    xSemaphoreTake(conDone, portMAX_DELAY);
}

// ----- the wall clock: 2026-10-17 15:37:00 UTC plus the fake clock (main sets TZ to UTC), so TimeText reads 3:37 -----
// The firmware may set it (sys/clock.c: by hand, `clock`, `time unset`): from then on it counts from what was set.
static bool wallSet;
static time_t wallBase;
static double wallAt;
void host_wall_set(time_t t) { wallBase = t; wallAt = host_now(); wallSet = true; }
time_t host_time(time_t *out)
{
    extern int host_realtime;
    if (wallSet) { time_t t = wallBase + (time_t)(host_now() - wallAt); if (out) *out = t; return t; }
    if (host_realtime) { time_t t = time(NULL); if (out) *out = t; return t; }   // the simulator: the Mac's clock
    time_t t = (time_t)1792251420 + (time_t)host_now();
    if (out) *out = t;
    return t;
}
