// The system's Settings (the prototype's SCREENS.settings, wifi, volume, brightness, battery, about; sheet 25–30): a
// list of the device's settings, each opening its own screen.
#include "fig_os.h"
#include "fig_hw.h"
#include "audio.h"
#include "board.h"
#include "fig_version.h"
#include "fig_perm_int.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "fig_list.h"
#include "net.h"
#include "fig_device.h"
#include "fig_home.h"
#include "figos.h"
#include "widgets.h"

#define C 233.0f
#define PI_F FIG_PI
static inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

// ----- the device -----

static bool vibrate = true;
static int volume = 7, volumeBefore = 7, brightness = 8;

void fig_device_apply(void)
{
    char b[8];
    if (fig_has(FIG_HW_VIBRATION) && settings_get("vibrate", b, sizeof b)) vibrate = b[0] != '0';
    if (settings_get("vol", b, sizeof b)) volume = atoi(b);
    if (settings_get("bright", b, sizeof b)) brightness = atoi(b);
    if (volume < 0 || volume > 10) volume = 7;
    if (brightness < 1 || brightness > 8) brightness = 8;
    audio_volume(volume * 10);
    board_brightness(brightness * 100 / 8);
}
void fig_vibrate(unsigned ms)
{
    if (fig_has(FIG_HW_VIBRATION) && (!ms || (vibrate && !audio_recording())))
        board_vibrate(ms > 500 ? 500 : ms);
}
void fig__vibrate_sfx(int kind)
{
    if (kind == FIG_SFX_NOTIFY || kind == FIG_SFX_ALARM)
        fig_vibrate(kind == FIG_SFX_NOTIFY ? 75 : 200);
}
int fig_volume(void) { return volume; }
void fig_volume_set(int v)
{
    char b[8];
    volume = v < 0 ? 0 : v > 10 ? 10 : v;
    audio_volume(volume * 10);
    snprintf(b, sizeof b, "%d", volume);
    settings_set("vol", b);
}
void fig_mute_toggle(void)
{
    if (volume) { volumeBefore = volume; fig_volume_set(0); }
    else fig_volume_set(volumeBefore ? volumeBefore : 7);
}
void fig_volume_preview(int v) { volume = v < 0 ? 0 : v > 10 ? 10 : v; audio_volume(volume * 10); }
int fig_brightness(void) { return brightness; }
void fig_brightness_preview(int v) { brightness = v < 1 ? 1 : v > 8 ? 8 : v; board_brightness(brightness * 100 / 8); }
void fig_brightness_set(int v)
{
    char b[8];
    brightness = v < 1 ? 1 : v > 8 ? 8 : v;
    board_brightness(brightness * 100 / 8);
    snprintf(b, sizeof b, "%d", brightness);
    settings_set("bright", b);
}

// ----- the sliders (ui/pill.c): each page's pill and the row's, in PSRAM; the values are the device's, in stops -----

#define BRIGHT_STOPS 8
#define VOL_STOPS 11
static const float VOL_AT[VOL_STOPS] = { 0, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1 };
static const float BRIGHT_AT[BRIGHT_STOPS] = { 0.125f, 0.25f, 0.375f, 0.5f, 0.625f, 0.75f, 0.875f, 1 };
static struct { fig_pill_t vol, bright, row; float volV, brightV, rowV; fig_xf_t rowF; float rowA; bool rowShown; } *Pl;

static void pills_alloc(void) { if (!Pl) Pl = heap_caps_calloc(1, sizeof *Pl, MALLOC_CAP_SPIRAM); }
/// Where the row draws: through its item's transform, shrunk about its middle so its ends stay inside the glass as it
/// scrolls toward the edge (a list re-outlines its buttons' corners; a capsule keeps its shape).
static void pill_row_at(const fig_xf_t *f, float a)
{
    if (!Pl) return;
    const float R = 227, hw = 207, hh = 52;
    float cy = FIG_Y(f, hh), dy = fabsf(cy - C), cr = hh * f->k, q = (R - cr) * (R - cr) - dy * dy;
    float half = q > 0 ? sqrtf(q) + cr : cr, m = half / (hw * f->k);
    if (m > 1) m = 1;
    Pl->rowF = (fig_xf_t){ f->k * m, f->tx + (hw - C) * f->k * (1 - m), f->ty + (hh - C) * f->k * (1 - m) };
    Pl->rowA = a; Pl->rowShown = true;
}

// ----- a list of buttons (Settings, Wi-Fi) -----

#define MAXROWS 34                       // (Settings › Apps: its header and every app, 32 built-in and installed)
typedef struct { fig_list_t L; fig_button_t b[MAXROWS]; char sub[MAXROWS][48]; const char *head; int kind[MAXROWS]; } rows_t;

static void rows_item(fig_list_t *L, int i, const fig_xf_t *f, float a, float w, float h, float r, bool pressed)
{
    rows_t *R = L->ctx;
    if (i == 0) { fig_list_header(f, a, R->head, w / 2, 32); return; }
    if (R->kind[i] == 1) { fig_list_subheader(f, a, R->b[i].label, 28, 32); return; }
    if (R->kind[i] == 3) { pill_row_at(f, a); return; }      // the slider's own row (draw_moving draws it)
    if (R->kind[i] == 2) {          // a note
        fig_layer(fig_text_layer(&FIG_TYPE_BODY_SMALL, R->b[i].label, w - 48, 4, FIG_TEXT_CENTER), f, 24, 10, fig_theme()->onSurfaceVariant, a);
        return;
    }
    fig_button_draw(f, a, &R->b[i], 0, 0, w, h, r, 1, pressed);
}

static void rows_layout(rows_t *R, int n)
{
    R->L.n = n; R->L.draw = rows_item; R->L.ctx = R;
    R->L.h[0] = FIG_LIST_HEADER_H; R->L.w[0] = FIG_LIST_HEADER_W; R->L.r0[0] = 0;
    for (int i = 1; i < n; i++) {
        R->L.w[i] = R->kind[i] == 2 ? 340 : FIG_ROW_W;
        R->L.r0[i] = R->kind[i] ? 0 : FIG_RADIUS_L;
        R->L.h[i] = R->kind[i] == 1 ? 80 : R->kind[i] == 2 ? 140 : R->kind[i] == 3 ? 104 : (int16_t)fig_button_height(&R->b[i], FIG_ROW_W);
    }
    fig_list_reset(&R->L, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, false);
}

// ----- Settings -----

static rows_t *Sp;                        // PSRAM
#define S (*Sp)
extern const fig_screen_t FIG_SCREEN_WIFI, FIG_SCREEN_VOLUME, FIG_SCREEN_BRIGHTNESS, FIG_SCREEN_BATTERY, FIG_SCREEN_ABOUT, FIG_SCREEN_APPS,
                          FIG_SCREEN_LINK, FIG_SCREEN_DISPLAY;
static void off_after_name(char *out, size_t n, int sec) { if (sec >= 60) snprintf(out, n, "%d min", (sec / 60) % 100); else snprintf(out, n, "%d s", sec % 100); }
extern int link_host_count(void);

// The rows this board shows (fig_hw.h): Volume is Lights on a board with LEDs and no speaker; Battery only with one.
// sRow[k] is the row shown k-th (1…), sN how many with the header.
static int sRow[13], sN;
static bool lightsRow(void) { return !fig_has(FIG_HW_SPEAKER) && fig_has(FIG_HW_LEDS); }
static void settings_rows(void)
{
    sN = 1;
    for (int i = 1; i < 11; i++) {
        if (i == 5 && !fig_has(FIG_HW_BATTERY)) continue;
        if (i != 3 || fig_has(FIG_HW_SPEAKER) || fig_has(FIG_HW_LEDS)) sRow[sN++] = i;
        if (i == 3 && fig_has(FIG_HW_VIBRATION)) sRow[sN++] = 12;
    }
    sRow[sN++] = 11;                                     // Date & time, last (sys/datetime_ui.c)
}
static const char *const LIGHTS_NAME[4] = { "Off", "Low", "Medium", "High" };
extern int fig__leds_strength(void);
extern void fig__leds_strength_set(int s);

static void settings_fill(void)
{
    char ssid[40] = "";
    settings_get("ssid", ssid, sizeof ssid);
    int bat = board_battery(NULL, NULL);
    memset(S.kind, 0, sizeof S.kind);
    S.head = "Settings";
    snprintf(S.sub[1], sizeof S.sub[1], "%s", net_up() ? (ssid[0] ? ssid : "Connected") : "Not connected");
    int nh = link_host_count();
    if (nh) snprintf(S.sub[2], sizeof S.sub[2], nh == 1 ? "1 app on a computer" : "%d apps on computers", nh);
    else snprintf(S.sub[2], sizeof S.sub[2], "None paired");
    snprintf(S.sub[3], sizeof S.sub[3], volume ? "%d of 10" : "Muted", volume);
    char off[12];
    off_after_name(off, sizeof off, fig_screen_off_after());
    if (fig_screen_off_after() > 0) snprintf(S.sub[4], sizeof S.sub[4], "%d of 8 · off after %s", brightness, off);
    else snprintf(S.sub[4], sizeof S.sub[4], "%d of 8", brightness);
    snprintf(S.sub[5], sizeof S.sub[5], "%d%%", bat < 0 ? 0 : bat);
    const struct { int icon; const char *label; } rows[] = { { 0 }, { FIG_ICON_WIFI, "Wi-Fi" }, { FIG_ICON_DEVICES, "Connected devices" },
        { FIG_ICON_VOLUME, "Volume" }, { FIG_ICON_LIGHT_MODE, "Display" }, { FIG_ICON_BATTERY, "Battery" }, { FIG_ICON_PLAY, "Gestures" },
        { FIG_ICON_INFO, "About" }, { FIG_ICON_WATCH, "Face" }, { FIG_ICON_APPS, "Apps" }, { FIG_ICON_SETTINGS, "System" },
        { FIG_ICON_SCHEDULE, "Date & time" }, { FIG_ICON_NOTIFICATIONS, "Vibration" } };
    { extern void fig__datetime_row_line(char *out, size_t n); fig__datetime_row_line(S.sub[11], sizeof S.sub[11]); }
    snprintf(S.sub[12], sizeof S.sub[12], "Alerts and alarms");
    snprintf(S.sub[6], sizeof S.sub[6], "Take the tour");
    snprintf(S.sub[8], sizeof S.sub[8], "%s", fig__face_name());            // Face: the current one (an app's name too)
    const fig_app_t *fa = fig_face_app();
    if (fa) snprintf(S.sub[9], sizeof S.sub[9], "%s is the face", fa->name);
    snprintf(S.sub[10], sizeof S.sub[10], "Safe mode, reset");
    if (lightsRow()) snprintf(S.sub[3], sizeof S.sub[3], "%s", LIGHTS_NAME[fig__leds_strength()]);
    settings_rows();
    for (int k = 1; k < sN; k++) {
        int i = sRow[k];
        bool lights = i == 3 && lightsRow();
        S.b[k] = (fig_button_t){ .icon = lights ? FIG_ICON_LIGHTBULB : rows[i].icon, .label = lights ? "Lights" : rows[i].label,
                                 .sub = i < 7 || i == 8 || (i == 9 && fa) || i >= 10 ? S.sub[i] : NULL, .trailing = FIG_TRAIL_NONE };
        if (i == 12) S.b[k].trailing = vibrate ? FIG_TRAIL_SWITCH_ON : FIG_TRAIL_SWITCH_OFF;
    }
}
static void settings_enter(void)
{
    if (!Sp) Sp = heap_caps_calloc(1, sizeof(rows_t), MALLOC_CAP_SPIRAM);
    if (!Sp) return;
    settings_fill(); rows_layout(&S, sN);
}
static void settings_step(float dt) { if (!Sp) return; settings_fill(); fig_list_step(&S.L, dt); }
static void settings_draw(const fig_xf_t *f, float a) { fig_list_draw(&S.L, f, a); }
static void settings_press(float x, float y, bool d) { fig_list_press(&S.L, x, y, d); }
static void settings_tap(float x, float y)
{
    extern const fig_screen_t FIG_SCREEN_SYSTEM;
    extern const fig_screen_t FIG_SCREEN_LIGHTS;
    extern const fig_screen_t FIG_SCREEN_DATETIME;
    static const fig_screen_t *to[] = { NULL, &FIG_SCREEN_WIFI, &FIG_SCREEN_LINK, &FIG_SCREEN_VOLUME, &FIG_SCREEN_DISPLAY, &FIG_SCREEN_BATTERY, NULL, &FIG_SCREEN_ABOUT, NULL, &FIG_SCREEN_APPS, &FIG_SCREEN_SYSTEM, &FIG_SCREEN_DATETIME };
    int k = fig_list_hit(&S.L, x, y);
    if (k < 1 || k >= sN) return;
    int i = sRow[k];
    if (i == 12) {
        vibrate = !vibrate;
        settings_set("vibrate", vibrate ? "1" : "0");
        fig_vibrate(vibrate ? 75 : 0);
        return;
    }
    if (i == 3 && lightsRow()) { fig_sfx(FIG_SFX_CLICK); fig_nav_push(&FIG_SCREEN_LIGHTS, FIG_ENTER_PUSH); return; }
    fig_sfx(FIG_SFX_CLICK);
    if (i == 6) { fig_tour_start(); return; }            // Gestures: the tour, from the face
    if (i == 8) { fig__face_change(); return; }          // Face: home and the picker (also when an app is the face)
    fig_nav_push(to[i], FIG_ENTER_PUSH);
}
static bool settings_drag(int p, int axis, float dx, float dy, float v) { return fig_list_drag(&S.L, p, axis, dy); }
const fig_screen_t FIG_SCREEN_SETTINGS = { .name = "settings", .time = true, .enter = settings_enter, .step = settings_step,
                                         .draw = settings_draw, .press = settings_press, .tap = settings_tap, .drag = settings_drag };

// ----- Wi-Fi: sys/wifi_ui.c -----

// ----- Display: Brightness (the M pill as a row: it drags in place) and Screen off after (radio rows) -----

static const int OFF_AFTER[] = { 10, 15, 30, 60, 300 };
#define NOFF (int)(sizeof OFF_AFTER / sizeof OFF_AFTER[0])
#define ROW_PILL 2                    // the pill's row
#define ROW_OFF 4                     // the first radio
static rows_t *Dp;
#define Dsp (*Dp)
static void bright_format(float v, char *out, int n) { snprintf(out, n, "%d", (int)roundf(v * BRIGHT_STOPS)); }
static void bright_changed(float v, bool done, void *ctx)
{
    int b = (int)roundf(v * BRIGHT_STOPS);
    if (done) fig_brightness_set(b); else fig_brightness_preview(b);
}
static void display_fill(void)
{
    memset(Dsp.kind, 0, sizeof Dsp.kind);
    Dsp.head = "Display";
    Dsp.kind[1] = 1; Dsp.b[1].label = "Brightness";
    Dsp.kind[ROW_PILL] = 3;
    Dsp.kind[3] = 1; Dsp.b[3].label = "Screen off after";
    for (int k = 0; k < NOFF; k++) {
        bool on = fig_screen_off_after() == OFF_AFTER[k];
        off_after_name(Dsp.sub[ROW_OFF + k], sizeof Dsp.sub[ROW_OFF + k], OFF_AFTER[k]);
        Dsp.b[ROW_OFF + k] = (fig_button_t){ .icon = -1, .label = Dsp.sub[ROW_OFF + k], .kind = on ? FIG_BTN_TONAL : FIG_BTN_CONTAINER,
                                     .trailing = on ? FIG_TRAIL_RADIO_ON : FIG_TRAIL_RADIO_OFF };
    }
}
static void display_enter(void)
{
    if (!Dp) Dp = heap_caps_calloc(1, sizeof(rows_t), MALLOC_CAP_SPIRAM);
    pills_alloc();
    if (!Dp || !Pl) return;
    display_fill(); rows_layout(&Dsp, ROW_OFF + NOFF);
    Pl->rowV = brightness / (float)BRIGHT_STOPS;
    Pl->row = (fig_pill_t){ .axis = FIG_PILL_H, .size = FIG_PILL_M, .value = &Pl->rowV, .stops = BRIGHT_AT, .n = BRIGHT_STOPS,
                            .icon = FIG_ICON_LIGHT_MODE, .format = bright_format, .changed = bright_changed, .no_fold = true, .nub = 112 };
    fig_pill_init(&Pl->row);
}
static void display_step(float dt)
{
    if (!Dp || !Pl) return;
    display_fill(); fig_list_step(&Dsp.L, dt);
    if (!Pl->row.st.dragging) Pl->rowV = brightness / (float)BRIGHT_STOPS;
    fig_pill_step(&Pl->row, dt);
}
static void display_draw(const fig_xf_t *f, float a) { if (Pl) Pl->rowShown = false; if (Dp) fig_list_draw(&Dsp.L, f, a); }
static void display_moving(const fig_xf_t *f, float a) { if (Pl && Pl->rowShown) fig_pill_draw(&Pl->rowF, Pl->rowA, &Pl->row); }
static bool display_box(int b[4]) { return Pl && Pl->rowShown && fig_pill_moving_box(&Pl->row, b); }
static bool display_claim(float x, float y) { return Pl && Pl->rowShown && fig_pill_swipe_claim(&Pl->row, x, y); }
static void display_press(float x, float y, bool d) { fig_list_press(&Dsp.L, x, y, d); if (Pl) fig_pill_press(&Pl->row, x, y, d && Pl->rowShown); }
static void display_tap(float x, float y)
{
    if (Pl && Pl->rowShown && fig_pill_tap(&Pl->row, x, y)) return;
    int i = fig_list_hit(&Dsp.L, x, y);
    if (i < ROW_OFF || i >= ROW_OFF + NOFF) return;
    fig_sfx(FIG_SFX_CLICK);
    fig_screen_off_after_set(OFF_AFTER[i - ROW_OFF]);
}
static bool display_drag(int p, int axis, float dx, float dy, float v)
{
    if (Pl && (Pl->row.st.dragging || (p == FIG_DRAG_BEGIN && axis == 0))) return fig_pill_drag(&Pl->row, p, axis, dx, dy, v);
    return fig_list_drag(&Dsp.L, p, axis, dy);
}
const fig_screen_t FIG_SCREEN_DISPLAY = { .name = "display", .time = true, .enter = display_enter, .step = display_step,
                                        .draw = display_draw, .press = display_press, .tap = display_tap, .drag = display_drag,
                                        .draw_moving = display_moving, .moving_box = display_box, .swipe_claim = display_claim };

// ----- Volume and Brightness: the disc pill. The page is the slider; a swipe right is back; mute stays quick settings' tile -----

static void still(const fig_xf_t *f, float a) { (void)f; (void)a; }

static void vol_format(float v, char *out, int n) { int i = (int)roundf(v * 10); if (i) snprintf(out, n, "%d", i); else snprintf(out, n, "Off"); }
static void vol_changed(float v, bool done, void *ctx)
{
    int i = (int)roundf(v * 10);
    if (done) fig_volume_set(i); else fig_volume_preview(i);
}
static void volume_enter(void)
{
    pills_alloc();
    if (!Pl) return;
    Pl->volV = volume / 10.0f;
    Pl->vol = (fig_pill_t){ .axis = FIG_PILL_V, .size = FIG_PILL_DISC, .value = &Pl->volV, .stops = VOL_AT, .n = VOL_STOPS,
                            .icon = FIG_ICON_VOLUME, .icon_off = FIG_ICON_VOLUME_OFF, .format = vol_format, .changed = vol_changed };
    fig_pill_init(&Pl->vol);
}
static void volume_step(float dt) { if (!Pl) return; if (!Pl->vol.st.dragging) Pl->volV = volume / 10.0f; fig_pill_step(&Pl->vol, dt); }
static void volume_moving(const fig_xf_t *f, float a) { if (Pl) fig_pill_draw(f, a, &Pl->vol); }
static bool volume_box(int b[4]) { return Pl && fig_pill_moving_box(&Pl->vol, b); }
static void volume_press(float x, float y, bool down) { if (Pl) fig_pill_press(&Pl->vol, x, y, down); }
static void volume_tap(float x, float y) { if (Pl) fig_pill_tap(&Pl->vol, x, y); }
static bool volume_drag(int p, int axis, float dx, float dy, float v) { return Pl && fig_pill_drag(&Pl->vol, p, axis, dx, dy, v); }
const fig_screen_t FIG_SCREEN_VOLUME = { .name = "volume", .enter = volume_enter, .step = volume_step, .draw = still, .draw_moving = volume_moving,
                                         .moving_box = volume_box, .press = volume_press, .tap = volume_tap, .drag = volume_drag };

static void bright_enter(void)
{
    pills_alloc();
    if (!Pl) return;
    Pl->brightV = brightness / (float)BRIGHT_STOPS;
    Pl->bright = (fig_pill_t){ .axis = FIG_PILL_V, .size = FIG_PILL_DISC, .value = &Pl->brightV, .stops = BRIGHT_AT, .n = BRIGHT_STOPS,
                               .icon = FIG_ICON_LIGHT_MODE, .format = bright_format, .changed = bright_changed };
    fig_pill_init(&Pl->bright);
}
static void bright_step(float dt) { if (!Pl) return; if (!Pl->bright.st.dragging) Pl->brightV = brightness / (float)BRIGHT_STOPS; fig_pill_step(&Pl->bright, dt); }
static void bright_moving(const fig_xf_t *f, float a) { if (Pl) fig_pill_draw(f, a, &Pl->bright); }
static bool bright_box(int b[4]) { return Pl && fig_pill_moving_box(&Pl->bright, b); }
static void bright_press(float x, float y, bool down) { if (Pl) fig_pill_press(&Pl->bright, x, y, down); }
static void bright_tap(float x, float y) { if (Pl) fig_pill_tap(&Pl->bright, x, y); }
static bool bright_drag(int p, int axis, float dx, float dy, float v) { return Pl && fig_pill_drag(&Pl->bright, p, axis, dx, dy, v); }
const fig_screen_t FIG_SCREEN_BRIGHTNESS = { .name = "brightness", .enter = bright_enter, .step = bright_step, .draw = still, .draw_moving = bright_moving,
                                             .moving_box = bright_box, .press = bright_press, .tap = bright_tap, .drag = bright_drag };

// ----- Lights (a board with LEDs: leds.c): the disc pill, four stops; the LEDs show each as it's turned to -----

static float lightsV;
static fig_pill_t lightsP;
static void lights_format(float v, char *out, int n) { snprintf(out, n, "%s", LIGHTS_NAME[(int)roundf(v * 3)]); }
static void lights_changed(float v, bool done, void *ctx) { fig__leds_strength_set((int)roundf(v * 3)); }
static const float LIGHTS_AT[4] = { 0, 1 / 3.0f, 2 / 3.0f, 1 };
static void lights_enter(void)
{
    lightsV = fig__leds_strength() / 3.0f;
    lightsP = (fig_pill_t){ .axis = FIG_PILL_V, .size = FIG_PILL_DISC, .value = &lightsV, .stops = LIGHTS_AT, .n = 4,
                            .icon = FIG_ICON_LIGHTBULB, .format = lights_format, .changed = lights_changed };
    fig_pill_init(&lightsP);
}
static void lights_step(float dt) { fig_pill_step(&lightsP, dt); }
static void lights_moving(const fig_xf_t *f, float a) { fig_pill_draw(f, a, &lightsP); }
static bool lights_box(int b[4]) { return fig_pill_moving_box(&lightsP, b); }
static void lights_press(float x, float y, bool down) { fig_pill_press(&lightsP, x, y, down); }
static void lights_tap(float x, float y) { fig_pill_tap(&lightsP, x, y); }
static bool lights_drag(int p, int axis, float dx, float dy, float v) { return fig_pill_drag(&lightsP, p, axis, dx, dy, v); }
const fig_screen_t FIG_SCREEN_LIGHTS = { .name = "lights", .enter = lights_enter, .step = lights_step, .draw = still, .draw_moving = lights_moving,
                                         .moving_box = lights_box, .press = lights_press, .tap = lights_tap, .drag = lights_drag };

// ----- battery -----

static fig_spring_t batP;
static void battery_enter(void)
{
    fig_spring_init(&batP, 0, FIG_SPRING_WEAR_EXPRESSIVE_SLOW_SPATIAL, 0.001f);
    fig_spring_to(&batP, clamp01(board_battery(NULL, NULL) / 100.0f));
}
static void battery_step(float dt) { fig_spring_step(&batP, dt); }
static void battery_draw(const fig_xf_t *f, float a)
{
    const fig_theme_t *th = fig_theme();
    bool usb = false, charging = false;
    int bat = board_battery(&usb, &charging);
    // the ring: 12 dp, 2 dp from the edge, a 60° gap at the top for TimeText
    const float r = 217 * f->k, a0 = -PI_F / 2 + PI_F / 6, sweep = 2 * PI_F * (1 - 60.0f / 360);
    fig_gfx_arc(FIG_X(f, C), FIG_Y(f, C), r, 24 * f->k, a0, a0 + sweep, th->surfaceContainer, a);
    float p = clamp01(batP.value);
    if (p > 0.002f) fig_gfx_arc(FIG_X(f, C), FIG_Y(f, C), r, 24 * f->k, a0, a0 + sweep * p, th->primary, a);
    fig_icon(f, FIG_ICON_BATTERY, C, 162, 48, th->onSurfaceVariant, a);
    char b[16];
    snprintf(b, sizeof b, "%d%%", bat < 0 ? 0 : bat);
    fig_text_c(&FIG_TYPE_NUMERAL_LARGE, b, f, C, 186, th->onSurface, a);
    fig_text_c(&FIG_TYPE_BODY_MEDIUM, usb ? "On USB power" : "On battery", f, C, 282, th->onSurface, a);
    fig_text_c(&FIG_TYPE_BODY_SMALL, charging ? "Charging" : "Not charging", f, C, 318, th->onSurfaceVariant, a);
}
const fig_screen_t FIG_SCREEN_BATTERY = { .name = "battery", .time = true, .enter = battery_enter, .step = battery_step, .draw = battery_draw };

// ----- about: cards of facts -----

static fig_list_t *abp;
#define ab (*abp)
static char nameLine[40], systemLine[48];
static const char *const AB[][2] = {
    { "Name", "" },
    { "Device", "" },
    { "Screen", "" },
    { "System", "" },
    { "Apps", "" },
};
static char appsLine[16], screenLine[48];
/// Row i's value (the board's own: board.h)
static const char *about_value(int i)
{
    switch (i) {
    case 1: return nameLine;
    case 2: return board_name();
    case 3: return screenLine;
    case 4: return systemLine;
    case 5: return appsLine;
    default: return "";
    }
}
static void about_item(fig_list_t *L, int i, const fig_xf_t *f, float a, float w, float h, float r, bool pressed)
{
    const fig_theme_t *th = fig_theme();
    if (i == 0) { fig_list_header(f, a, "About", w / 2, 32); return; }
    fig_rrect(f, 0, 0, w, h, r, th->surfaceContainer, a);
    fig_text(&FIG_TYPE_TITLE_MEDIUM, AB[i - 1][0], f, 28, 24, th->onSurface, a);
    fig_layer(fig_text_layer(&FIG_TYPE_BODY_LARGE, about_value(i), 358, 4, FIG_TEXT_LEFT), f, 28, 24 + 36 + 4, th->onSurfaceVariant, a);
}
static void about_enter(void)
{
    if (!abp) abp = fig_list_alloc();
    if (!abp) return;
    snprintf(systemLine, sizeof systemLine, "figOS " FIG_OS_VERSION ", %s", fig_os_commit());
    snprintf(appsLine, sizeof appsLine, "%d", fig_app_count());              // (the names: Settings › Apps)
    extern const char *link_device_name(void);
    snprintf(nameLine, sizeof nameLine, "%s", link_device_name());
    snprintf(screenLine, sizeof screenLine, "%d \xC3\x97 %d px %s", FIG_W, FIG_H,
             board_caps() & BOARD_CAP_EMISSIVE ? "AMOLED, CO5300" : "IPS LCD, GC9A01");
    ab.n = 6; ab.draw = about_item;
    ab.h[0] = FIG_LIST_HEADER_H; ab.w[0] = FIG_LIST_HEADER_W; ab.r0[0] = 0;
    for (int i = 1; i < 6; i++) {
        const fig_text_layer_t *t = fig_text_layer(&FIG_TYPE_BODY_LARGE, about_value(i), 358, 4, FIG_TEXT_LEFT);
        ab.h[i] = (int16_t)(24 + 36 + 4 + (t ? t->box_h : 36) + 24); ab.w[i] = FIG_ROW_W; ab.r0[i] = FIG_RADIUS_L;
    }
    fig_list_reset(&ab, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, false);
}
static void about_step(float dt) { fig_list_step(&ab, dt); }
static void about_draw(const fig_xf_t *f, float a) { fig_list_draw(&ab, f, a); }
static bool about_drag(int p, int axis, float dx, float dy, float v) { return fig_list_drag(&ab, p, axis, dy); }
const fig_screen_t FIG_SCREEN_ABOUT = { .name = "about", .time = true, .enter = about_enter, .step = about_step, .draw = about_draw, .drag = about_drag };

// ----- Apps: every app; an app's own page (Use as watch face, for an app that can be the face; Open) -----

static rows_t *Ap;                        // the list (PSRAM)
static const fig_app_t *appRow[MAXROWS];
static const fig_app_t *appShown;          // the app page's
extern const fig_screen_t FIG_SCREEN_APP;

static void app_avatar(const fig_xf_t *f, float a, float cx, float cy, float size, void *ctx)
{
    const fig_app_t *app = ctx;
    fig__set_theme(fig_theme_for_seed(fig_app_seed(app)));
    const fig_theme_t *th = fig_theme();
    if (app->icon_image || app->draw_icon) fig_app_icon(f, a, app, cx, cy, size);
    else { fig_circle(f, cx, cy, size / 2, th->onPrimaryContainer, a); fig_icon(f, app->icon, cx, cy, size * 0.55f, th->primaryContainer, a); }
    fig__set_theme(NULL);
}
static void apps_enter(void)
{
    if (!Ap) Ap = heap_caps_calloc(1, sizeof(rows_t), MALLOC_CAP_SPIRAM);
    if (!Ap) return;
    memset(Ap->kind, 0, sizeof Ap->kind);
    Ap->head = "Apps";
    int n = 1;
    const fig_app_t *fa = fig_face_app();
    for (int i = 0; i < fig_app_count() && n < MAXROWS; i++, n++) {
        const fig_app_t *a = fig_app_at(i);
        appRow[n] = a;
        Ap->b[n] = (fig_button_t){ .icon = -1, .draw_avatar = app_avatar, .ctx = (void *)a, .label = a->name, .sub = a == fa ? "Face" : NULL };
    }
    rows_layout(Ap, n);
}
static void apps_step(float dt) { if (Ap) fig_list_step(&Ap->L, dt); }
static void apps_draw(const fig_xf_t *f, float a) { if (Ap) fig_list_draw(&Ap->L, f, a); }
static void apps_press(float x, float y, bool d) { if (Ap) fig_list_press(&Ap->L, x, y, d); }
static void apps_tap(float x, float y)
{
    int i = Ap ? fig_list_hit(&Ap->L, x, y) : -1;
    if (i < 1 || i >= Ap->L.n) return;
    fig_sfx(FIG_SFX_CLICK);
    appShown = appRow[i];
    fig_nav_push(&FIG_SCREEN_APP, FIG_ENTER_PUSH);
}
static bool apps_drag(int p, int axis, float dx, float dy, float v) { return Ap ? fig_list_drag(&Ap->L, p, axis, dy) : false; }
const fig_screen_t FIG_SCREEN_APPS = { .name = "apps", .time = true, .enter = apps_enter, .step = apps_step, .draw = apps_draw,
                                       .press = apps_press, .tap = apps_tap, .drag = apps_drag };

static rows_t *Pp;                        // an app's page
static int rowFace = -1, rowOpen = -1, rowMic = -1;
static void app_fill(void)
{
    const fig_app_t *a = appShown;
    memset(Pp->kind, 0, sizeof Pp->kind);
    Pp->head = a->name;
    int n = 1;
    rowFace = rowOpen = rowMic = -1;
    if (a->face_screen) {
        bool on = fig_face_app() == a;
        rowFace = n;
        Pp->b[n++] = (fig_button_t){ .icon = -1, .label = "Use as face", .sub = on ? "Home opens it" : NULL, .trailing = on ? FIG_TRAIL_SWITCH_ON : FIG_TRAIL_SWITCH_OFF };
    }
    fig_perm_t mic = fig_permission(a, FIG_PERM_MIC);
    if (mic != FIG_PERM_ASK) {           // it asked: the answer, and the switch to change it
        rowMic = n;
        Pp->b[n++] = (fig_button_t){ .icon = FIG_ICON_MIC, .label = "Microphone", .sub = mic == FIG_PERM_ALLOWED ? "Allowed while you use it" : "Not allowed",
                                     .trailing = mic == FIG_PERM_ALLOWED ? FIG_TRAIL_SWITCH_ON : FIG_TRAIL_SWITCH_OFF };
    }
    if (a->on_open) { rowOpen = n; Pp->b[n++] = (fig_button_t){ .icon = FIG_ICON_PLAY, .label = "Open" }; }
    Pp->L.n = n;
}
static void app_enter(void)
{
    if (!Pp) Pp = heap_caps_calloc(1, sizeof(rows_t), MALLOC_CAP_SPIRAM);
    if (!Pp || !appShown) return;
    app_fill();
    rows_layout(Pp, Pp->L.n);
}
static void app_step(float dt) { if (!Pp || !appShown) return; int n = Pp->L.n; app_fill(); if (Pp->L.n != n) rows_layout(Pp, Pp->L.n); fig_list_step(&Pp->L, dt); }
static void app_draw(const fig_xf_t *f, float a) { if (Pp && appShown) fig_list_draw(&Pp->L, f, a); }
static void app_press(float x, float y, bool d) { if (Pp) fig_list_press(&Pp->L, x, y, d); }
static void app_tap(float x, float y)
{
    int i = Pp ? fig_list_hit(&Pp->L, x, y) : -1;
    if (i < 1) return;
    fig_sfx(FIG_SFX_CLICK);
    if (i == rowFace) fig_face_app_set(appShown, fig_face_app() != appShown);   // the user's choice: no question asked
    else if (i == rowMic) fig__perm_set(appShown, FIG_PERM_MIC, fig_permission(appShown, FIG_PERM_MIC) == FIG_PERM_ALLOWED ? FIG_PERM_DENIED : FIG_PERM_ALLOWED);
    else if (i == rowOpen) { fig_nav_jump(NULL); if (fig_nav_root() != appShown->face_screen) appShown->on_open(); }
}
static bool app_drag(int p, int axis, float dx, float dy, float v) { return Pp ? fig_list_drag(&Pp->L, p, axis, dy) : false; }
const fig_screen_t FIG_SCREEN_APP = { .name = "app settings", .time = true, .enter = app_enter, .step = app_step, .draw = app_draw,
                                      .press = app_press, .tap = app_tap, .drag = app_drag };
