// The gesture tour (nav-model §4.8; the prototype's `tour`): on the first start (setting "tour.done" unset) and from
// Settings › Gestures. It goes on 0.5 s after you've done a step, and ends on the face. Skip (a tonal EdgeButton) asks
// "End the tour?" (an AlertDialog) and ends it on yes. Either way "tour.done" is set.
//
// It draws only on the rim, so the screen it teaches stays in view and in reach:
//   - the instruction: one line of curved text in a capsule at 12 o'clock, in the top bar's band (top-bar-pattern.md),
//     in `primary` (the OS speaking), the same place on every step and every screen. It covers the screen's own top
//     bar and TimeText while the tour runs; no step asks for them.
//   - a button: a short arc on the rim beside it, pulsing (BOARD_BTN_*_DEG, core/board.h). The knob: an arc running
//     clockwise down the right side of the rim; the knob's press: the whole rim pulses.
//   - a gesture: a ghost finger (a 64 px circle) moving along it, drawn over the screen and the capsule.
//   - Skip: the EdgeButton, only on the face (and its pages) and the launcher, where the bottom is the OS's.
// The capsule must stay inside ±70° of 12 o'clock and clear of a button's arc: an instruction that doesn't is logged as
// an error (figos check and make test fail), and the fix is shorter words.
//
// Steps, adapted to what figOS has: swipe up (apps) · tap an app · swipe right (back) · top (the face) · bottom ×1
// (the launcher, from anywhere) · top (the face again) · swipe down on the face (quick settings: they come down on the
// system's screens, not over an app's, where the pull down is the app's) · swipe up (close them) · swipe
// right (notifications) · swipe left (the face) · swipe left again (tiles, when an app has one) · bottom ×2 (lock: the
// second press within 250 ms turns the screen off; the launcher never shows) · a press or a tap (wake) · bottom hold (power) ·
// Cancel.
//
// Cost: no scrim (a translucent full-screen layer every frame is what the board can't afford); the capsule, the arcs
// and the ghost are bounded, and the frame is skipped between the ghost's loops.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "fig_os.h"
#include "fig_hw.h"
#include "fig_dialog.h"
#include "esp_log.h"
#include "fig_curved_text.h"
#include "fig_device.h"
#include "fig_home.h"
#include "figos.h"
#include "widgets.h"
#include "board.h"

#define C 233.0f
static inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

typedef enum { B_NONE, B_TOP, B_BOTTOM, B_KNOB } btn_t;   // B_KNOB: an arc running down the rim (turn it)
typedef struct {
    const char *text;
    float path[4];                   // the ghost: from (x0, y0) to (x1, y1); all 0: none
    btn_t btn;                       // the arc at a button
    bool (*done)(void);
    bool noSkip;                     // Skip hidden (it would sit on what the step asks you to tap)
} step_t;

static bool still(void) { return !fig_nav_moving() && !fig__home_paging(); }
static bool d_apps(void) { return fig_nav_top() == &FIG_SCREEN_LAUNCHER && still(); }
static bool d_app(void) { return fig_nav_depth() >= 3 && still(); }
static bool d_back(void) { return fig_nav_top() == &FIG_SCREEN_LAUNCHER && still(); }
static bool d_home(void) { return fig_nav_depth() == 1 && still() && fig__home_page() == FIG_PAGE_FACE; }
static bool d_qs(void) { return fig_nav_top() == &FIG_SCREEN_QS && still(); }
static bool d_qs_closed(void) { return fig_nav_depth() == 1 && still(); }
static bool d_notes(void) { return fig_nav_depth() == 1 && still() && fig__home_page() == FIG_PAGE_NOTES; }
static bool d_face(void) { return fig_nav_depth() == 1 && still() && fig__home_page() == FIG_PAGE_FACE; }
static bool d_tiles(void) { return fig_nav_depth() == 1 && still() && fig__home_page() >= 2; }
static bool d_locked(void) { return fig_locked(); }
static bool d_woke(void) { return !fig_locked(); }
static bool d_power(void) { return fig_power_menu_up(); }
static bool d_cancel(void) { return !fig_power_menu_up() && !fig_dialog_any(); }

// On a board with a knob (the CrowPanel: fig_hw.h): its own tour. The knob's press is the top button, a turn moves
// through the launcher, pages the home and sets quick settings' brightness, a long press is the power menu.
extern int fig__rotary_turns(void);
extern int fig__launcher_focus(void);
static int turns0;
static bool d_focus(void) { return fig_nav_top() == &FIG_SCREEN_LAUNCHER && fig__launcher_focus() >= 0 && still(); }
static bool d_turned(void) { return fig__rotary_turns() != turns0 && still(); }
static bool d_qs_turned(void) { return fig_nav_top() == &FIG_SCREEN_QS && d_turned(); }
enum { K_TILES = 4 };
static const step_t KSTEPS[] = {
    { "Press the knob for apps", { 0 }, B_TOP, d_apps },
    { "Turn the knob to pick one", { 0 }, B_KNOB, d_focus },
    { "Press the knob to open it", { 0 }, B_TOP, d_app },
    { "Press it again for the face", { 0 }, B_TOP, d_home },
    { "Turn the knob for tiles", { 0 }, B_KNOB, d_tiles },
    { "Turn back for notifications", { 0 }, B_KNOB, d_notes },
    { "Turn to the face again", { 0 }, B_KNOB, d_face },
    { "Swipe down from the top", { 233, 20, 233, 260 }, B_NONE, d_qs },
    { "Turn the knob for brightness", { 0 }, B_KNOB, d_qs_turned },
    { "Swipe up to close", { 233, 330, 233, 120 }, B_NONE, d_qs_closed },
    { "Hold the knob for power", { 0 }, B_TOP, d_power, true },
    { "Tap Cancel", { 0 }, B_NONE, d_cancel, true },
};
#define NKSTEPS (int)(sizeof KSTEPS / sizeof KSTEPS[0])

enum { S_TILES = 10 };
static const step_t STEPS[] = {
    { "Swipe up for apps", { 233, 330, 233, 120 }, B_NONE, d_apps },
    { "Tap an app", { 233, 233, 233, 233 }, B_NONE, d_app, true },       // the ghost taps the middle app
    { "Swipe right to go back", { 60, 270, 360, 270 }, B_NONE, d_back },
    { "Press here", { 0 }, B_TOP, d_home },          // (the top button sits at 48°: the capsule must end before it)
    { "Press this button", { 0 }, B_BOTTOM, d_apps },
    { "Press here", { 0 }, B_TOP, d_home },
    { "Swipe down from the top", { 233, 20, 233, 260 }, B_NONE, d_qs },
    { "Swipe up to close", { 233, 330, 233, 120 }, B_NONE, d_qs_closed, true },   // (Skip would sit on quick settings)
    { "Swipe right for notifications", { 120, 270, 380, 270 }, B_NONE, d_notes },
    { "Swipe left for the face", { 380, 270, 120, 270 }, B_NONE, d_face },
    { "Swipe left for tiles", { 380, 270, 120, 270 }, B_NONE, d_tiles },
    { "Press this button twice", { 0 }, B_BOTTOM, d_locked },
    { "Press a button to wake it", { 0 }, B_NONE, d_woke },
    { "Hold this button", { 0 }, B_BOTTOM, d_power, true },
    { "Tap Cancel", { 0 }, B_NONE, d_cancel, true },
};
#define NSTEPS (int)(sizeof STEPS / sizeof STEPS[0])
#define SKIP_ARM_S 0.8f              // Skip answers only this long after a step begins
#define SKIP_H 112.0f                // EdgeButton Small (56 dp), tonal: the only bottom button while a step shows
#define BAND_THICK 44.0f             // the top bar's band (top_bar.c): 4 px in from the glass, 44 px thick
#define BAND_MID (229.0f - BAND_THICK / 2)
#define BAND_MAX 70.0f               // the capsule's tips within ±70° of 12 o'clock: alone in the band, it may run a
                                     // little past TimeText's ±62° (nothing sits beside it)
#define BTN_HALF 11.0f               // a button arc's half sweep, degrees
#define BTN_CLEAR 4.0f               // and the gap the capsule keeps from it

static struct { bool on, skipDown, skipIn, pass, handover, told, asking; int i; float t, wait, x0, y0; } T;   // told: this step's error logged
static bool knobTour(void) { return fig_has(FIG_HW_KNOB); }
static const step_t *steps(void) { return knobTour() ? KSTEPS : STEPS; }
static int nsteps(void) { return knobTour() ? NKSTEPS : NSTEPS; }

bool fig_tour_on(void) { return T.on; }

/// While Skip shows, the screens' own EdgeButtons are hidden and not hit: one bottom button at a time.
/// Skip shows only on the watch face (and its pages) and the launcher, where the bottom is the OS's: anywhere else
/// (quick settings, an app, a dialog) it would sit on that screen's own controls and a touch meant for them would end
/// the tour. A step that asks for a tap at the bottom hides it too.
static bool skip_shown(void)
{
    if (!T.on || steps()[T.i].noSkip || fig_dialog_any() || fig_nav_moving()) return false;
    return fig_nav_depth() == 1 || fig_nav_top() == &FIG_SCREEN_LAUNCHER;
}
static void own_bottom(void) { fig__edge_hidden = skip_shown(); }

static void skip_tiles(void) { if (T.i == (knobTour() ? K_TILES : S_TILES) && fig__home_tiles() == 0) T.i++; }

void fig_tour_start(void)
{
    fig_dialogs_close_now();
    fig_nav_home();
    if (fig_nav_depth() > 1) fig__home_reset();
    else fig__home_press();
    T.on = true; T.i = 0; T.t = 0; T.wait = 0; T.skipDown = false; T.told = false; T.asking = false; turns0 = fig__rotary_turns();
    own_bottom();
}

static void stop(const char *why)
{
    ESP_LOGI("tour", "%s at step %d", why, T.i + 1);
    T.on = false;
    own_bottom();
    settings_set("tour.done", "1");
}

void fig_tour_step(float dt)
{
    own_bottom();
    if (!T.on) return;
    const step_t *s = &steps()[T.i];
    T.t += dt;
    if (!s->done()) { T.wait = 0; return; }
    bool last = T.i == nsteps() - 1;
    T.wait += dt;
    if (T.wait < (last ? 1.2f : 0.5f)) return;
    if (last) {
        stop("done");
        if (fig_nav_depth() > 1) { fig_nav_home(); fig__home_reset(); }
        else if (fig__home_page() != FIG_PAGE_FACE) fig__home_press();
        return;
    }
    T.i++; T.t = 0; T.wait = 0; T.told = false;
    turns0 = fig__rotary_turns();
    skip_tiles();
    own_bottom();
}

/// The ghost's place and alpha now: it moves over 1.2 s of each 1.8 s (EasingStandard), fading in and out.
static bool ghost(const step_t *s, float *x, float *y, float *o)
{
    if (!s->path[0] && !s->path[1] && !s->path[2] && !s->path[3]) return false;
    float u = fmodf(T.t, 1.8f) / 1.2f;
    if (u >= 1) return false;
    // EasingStandard, as nav's (cubic-bezier 0.2, 0, 0, 1), by a few Newton steps
    float e = u, sx = u;
    for (int k = 0; k < 6; k++) {
        float q = 1 - sx, bx = 3 * q * q * sx * 0.2f + sx * sx * sx - u, d = 3 * q * q * 0.2f - 6 * q * sx * 0.2f + 3 * sx * sx;
        if (fabsf(d) < 1e-5f) break;
        sx = clamp01(sx - bx / d);
    }
    { float q = 1 - sx; e = 3 * q * sx * sx + sx * sx * sx; }
    *x = lerpf(s->path[0], s->path[2], e);
    *y = lerpf(s->path[1], s->path[3], e);
    *o = (u < 0.1f ? u * 10 : 1 - fmaxf(0, u - 0.8f) * 5) * 0.9f;
    return true;
}

/// The instruction's capsule: curved text in the top bar's band, centred on 12 o'clock (degrees: −90 at 12).
static void instruction(const step_t *s, const fig_theme_t *th)
{
    const char *label = s->text;
    if (BOARD_IS_STOPWATCH) {
        if (s->btn == B_TOP) label = "Press yellow A";
        else if (s->btn == B_BOTTOM) {
            if (s->done == d_locked) label = "Press blue B twice";
            else if (s->done == d_power) label = "Hold blue B";
            else label = "Press blue B";
        }
    }
    fig_curved_style_t st = fig_curved_top(&FIG_TYPE_ARC_SMALL);              // the top bar's capsule labels
    float cap = fig_text_cap_height(&FIG_TYPE_ARC_SMALL);
    st.radius = BAND_MID - cap / 2 + fig_curved_ascent(&st);                  // the caps centred on the band's middle
    st.max_sweep = 0;
    float px2deg = 180 / (FIG_PI * BAND_MID);
    float text = fig_curved_sweep(&st, label), half = text / 2 + FIG_PAD_SCREEN * px2deg;   // the capsule's tips
    float limit = BAND_MAX;
    if ((s->btn == B_TOP || s->btn == B_BOTTOM) && !knobTour()) {   // (the knob's press lights the whole rim)                              // and clear of the button's arc
        float deg = s->btn == B_TOP ? BOARD_BTN_TOP_DEG : BOARD_BTN_BOTTOM_DEG;
        float near = fminf(deg, 360 - deg) - BTN_HALF - BTN_CLEAR;
        if (near < limit) limit = near;
    }
    if (half > limit && !T.told) {
        T.told = true;
        ESP_LOGE("tour", "the instruction \"%s\" spans ±%.0f°, past ±%.0f°: shorter words", label, half, limit);
    }
    float capd = BAND_THICK / 2 * px2deg;                                     // the round caps' share of the sweep
    float t0 = (-90 - half + capd) * FIG_PI / 180, t1 = (-90 + half - capd) * FIG_PI / 180;
    fig_gfx_arc(C, C, BAND_MID, BAND_THICK, t0, t1, th->primary, 1);
    st.angle = -90;
    fig_curved_draw(&st, label, th->onPrimary, 1);
}

void fig_tour_draw(void)
{
    if (!T.on || T.asking) return;                       // (Skip's question is up: nothing over it)
    const step_t *s = &steps()[T.i];
    fig__set_theme(fig_theme_for_seed(fig_system_seed()));
    const fig_theme_t *th = fig_theme();
    fig_xf_t f = FIG_XF_ID;
    if (s->btn == B_KNOB) {                                      // the knob: an arc running clockwise down the right side
        float u = fmodf(T.t, 1.4f) / 1.4f;                       // one run each 1.4 s, fading at both ends
        float o = u < 0.15f ? u / 0.15f : u > 0.8f ? (1 - u) / 0.2f : 1;
        float a1 = (20 + 60 * u) * FIG_PI / 180, a0 = a1 - 26 * FIG_PI / 180;   // (its tail clear of the capsule's ±70°)
        fig_gfx_arc(C, C, 222, 10, a0 - 0.25f, a0, th->primary, 0.30f * o);    // its fading tail
        fig_gfx_arc(C, C, 222, 10, a0, a1, th->primary, 0.95f * o);
    } else if (s->btn == B_TOP && knobTour()) {                  // the knob's press: the whole rim pulses
        float k = 0.5f + 0.5f * sinf(T.t * 4.2f);
        fig_gfx_arc(C, C, 222, 6 + 4 * k, 0, 6.2832f, th->primary, 0.35f + 0.4f * k);
    } else if (s->btn != B_NONE) {                               // the button: a short arc on the rim beside it, pulsing
        // Leave the bottom 40° either side of 6 o'clock clear for Skip, including the halo.
        float deg = s->btn == B_TOP ? BOARD_BTN_TOP_DEG : BOARD_BTN_BOTTOM_DEG;   // (core/board.h)
        float mid = (deg - 90) * FIG_PI / 180, half = BTN_HALF * FIG_PI / 180;    // (gfx angles: 0 at 3 o'clock)
        if (skip_shown()) half = fminf(half, fmaxf(0, fabsf(deg - 180) - 40) * FIG_PI / 180);
        float k = 0.5f + 0.5f * sinf(T.t * 4.2f);                // about 0.7 pulses a second
        fig_gfx_arc(C, C, 224, 14 + 6 * k, mid - half - 0.03f * k, mid + half + 0.03f * k, th->primary, 0.18f + 0.14f * k);   // (its halo kept off Skip's bowl)
        fig_gfx_arc(C, C, 222, 10, mid - half, mid + half, th->primary, 0.75f + 0.25f * k);
    }
    instruction(s, th);
    float gx, gy, go;
    if (ghost(s, &gx, &gy, &go)) {                               // over everything: where the finger goes
        fig_circle(&f, gx, gy, 32, th->onSurface, 0.28f * go);
        fig_gfx_arc(gx, gy, 32, 3, 0, 6.2832f, th->onSurface, 0.55f * go);
    }
    fig__edge_hidden = false;
    if (skip_shown()) fig_edge_button(&f, 1, SKIP_H, -1, "Skip", true, T.skipDown);
    own_bottom();
    fig__set_theme(NULL);
}

static bool skip_hit(float x, float y) { fig__edge_hidden = false; bool h = fig_edge_button_hit(SKIP_H, x, y); own_bottom(); return h; }

// Skip asks first: a stray touch at the bottom (a finger resting there during a swipe) must not end the tour
static void skip_yes(void *ctx) { (void)ctx; T.asking = false; if (T.on) stop("skipped"); }
static void skip_no(void *ctx) { (void)ctx; T.asking = false; }
static void skip_ask(void)
{
    T.asking = true;
    fig_alert_open(&(fig_alert_t){ .icon = FIG_ICON_CLOSE, .title = "End the tour?",
                                   .text = "Settings \xE2\x80\xBA Gestures runs it again.",
                                   .on_confirm = skip_yes, .on_dismiss = skip_no, .on_swiped = skip_no });
}

bool fig_tour_touch(bool on, float x, float y)
{
    if (!T.on) { T.skipDown = false; return false; }
    const step_t *s = &steps()[T.i];
    if (T.pass) { if (!on) T.pass = false; return false; }          // a gesture that began on Skip: the screens'
    if (on && !T.skipDown) {
        if (!skip_shown() || T.t < SKIP_ARM_S || !skip_hit(x, y)) return false;   // (a step's first moments: a gesture carried over isn't Skip)
        T.skipDown = T.skipIn = true; T.x0 = x; T.y0 = y;
        return true;
    }
    if (!T.skipDown) return false;
    if (on) {
        // a finger that moves off Skip's start is a gesture, not a tap: the screens get it from here on (the swipe up
        // the first step asks for often starts that low)
        if (fabsf(x - T.x0) > 16 || fabsf(y - T.y0) > 16) { T.skipDown = false; T.pass = T.handover = true; return false; }
        T.skipIn = skip_hit(x, y);                 // (an up carries no position)
        return true;
    }
    T.skipDown = false;
    if (T.skipIn) { fig_sfx(FIG_SFX_CLICK); skip_ask(); }
    return true;
}

bool fig_tour_handover(float *x, float *y)
{
    if (!T.handover) return false;
    T.handover = false;
    *x = T.x0; *y = T.y0;
    return true;
}
