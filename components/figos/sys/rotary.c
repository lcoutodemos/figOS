// The knob (fig_hw.h; design/os/multi-size.md section 3.5): each frame's detents go to one owner. The toolkit's lists
// and controls offer themselves as they step (for the screen whose step runs), so every list screen scrolls by the knob
// and every slider and dial turns by it with no code in the app. A turn also lights the LEDs (leds.c).
#include "fig_os.h"
#include "fig_hw.h"
#include "fig_list.h"
#include "fig_list_detail.h"
#include "board.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define MAXOFFER 8
typedef struct { void *ctl; fig_rotary_fn fn; const fig_screen_t *s; } offer_t;
// (in PSRAM, made at the first offer: statics are internal RAM, which the network needs)
static offer_t *offers, *next;
static int nOffers, nNext;
static fig_list_t *list, *listNext;              // the last list stepped for its screen, this frame and the one before
static const fig_screen_t *listS, *listSNext;
static void *focus;                              // the control touched or turned last
static float level = -1;                         // where the knob is now 0…1, for the lights
static bool isValue;                             // a value it sets (fig_rotary_level), not a place (fig__rotary_place)
static bool passOn;                              // the screen's .rotary said the turn isn't its (fig__rotary_pass)

/// From a screen's .rotary, before returning false: the turn isn't the screen's now (the face's picker: its list's).
void fig__rotary_pass(void) { passOn = true; }

bool fig_has(uint32_t hw)
{
    uint32_t c = board_caps(), have = 0;
    if (c & BOARD_CAP_TOUCH) have |= FIG_HW_TOUCH;
    if (c & BOARD_CAP_TOP) have |= FIG_HW_TOP_BUTTON;
    if (c & BOARD_CAP_BOTTOM) have |= FIG_HW_BOTTOM_BUTTON;
    if (c & BOARD_CAP_KNOB) have |= FIG_HW_KNOB | FIG_HW_TOP_BUTTON;   // its press is the top button
    if (c & BOARD_CAP_IMU) have |= FIG_HW_IMU;
    if (c & BOARD_CAP_SPEAKER) have |= FIG_HW_SPEAKER;
    if (c & BOARD_CAP_MIC) have |= FIG_HW_MIC;
    if (c & BOARD_CAP_BATTERY) have |= FIG_HW_BATTERY;
    if (c & BOARD_CAP_POWER_OFF) have |= FIG_HW_POWER_OFF;
    if (c & BOARD_CAP_LEDS) have |= FIG_HW_LEDS;
    if (c & BOARD_CAP_RTC) have |= FIG_HW_RTC;
    if (c & BOARD_CAP_VIBRATION) have |= FIG_HW_VIBRATION;
    return (have & hw) == hw;
}

void fig_rotary_offer(void *ctl, fig_rotary_fn turn)
{
    if (!ctl || !turn) return;
    if (!offers) {
        offers = heap_caps_calloc(2 * MAXOFFER, sizeof(offer_t), MALLOC_CAP_SPIRAM);
        if (!offers) return;
        next = offers + MAXOFFER;
    }
    const fig_screen_t *s = fig_nav_current();
    for (int i = 0; i < nNext; i++) if (next[i].ctl == ctl) { next[i].fn = turn; next[i].s = s; return; }
    if (nNext < MAXOFFER) next[nNext++] = (offer_t){ ctl, turn, s };
}

void fig_rotary_focus(void *ctl) { focus = ctl; }
extern void fig__leds_tint(uint32_t rgb);
void fig_rotary_colour(uint32_t rgb) { fig__leds_tint(rgb); }
static bool inTurn;                              // a turn is being handed out (fig__rotary_input)
static void *touchCtl;
void fig_rotary_level(float v)
{
    level = v; isValue = true;
    // outside a turn: an app's own control changed under a finger (a tap on a stepper): the same light as its turn
    extern void fig__leds_knob(int detents, float level, bool value, bool used);
    if (!inTurn && v >= 0) { touchCtl = NULL; fig__leds_knob(0, v > 1 ? 1 : v, true, true); }
}
/// A place, not a value (a list's, the home's page, the launcher's app in focus): a dot on the lights, not a fill.
void fig__rotary_place(float v) { level = v; isValue = false; }

/// A list offers itself as it steps (list.c).
void fig__rotary_list(fig_list_t *L)
{
    const fig_screen_t *s = fig_nav_current();
    if (s && s != fig_nav_top()) return;          // a screen under a transition steps too: the top one's wins
    listNext = L; listSNext = s;
}

/// The frame's steps are about to run: what they offer is what the next frame's turns go to.
void fig__rotary_step_begin(void)
{
    if (offers) memcpy(offers, next, sizeof next[0] * nNext);
    nOffers = nNext; nNext = 0;
    list = listNext; listS = listSNext; listNext = NULL; listSNext = NULL;
}

extern bool fig__menu_rotary(int detents);
extern bool fig__dialog_rotary(int detents);
extern void fig__leds_knob(int detents, float level, bool value, bool used);

void fig__touch_begin(void *ctl);
static bool list_turn(fig_list_t *L, int d)
{
    scaling_list_t *l = &L->sl;
    if ((d < 0 && l->at_top && !fig_spring_moving(&l->nudge)) || (d > 0 && l->at_bottom && !fig_spring_moving(&l->nudge))) {
        fig_spring_kick(&l->over, d < 0 ? 900 : -900);        // at its end: a bump, and it comes back
        l->over.target = 0;
        return false;
    }
    sl_step_items(l, d);
    L->idle = 0;
    fig__touch_begin(L);                                   // the light follows the list as it moves there (fig__touch_list)
    return true;
}

/// A list's position 0…1 (for the gauge on the lights); < 0 when it all fits (nothing to scroll). (sl_indicator's pos is
/// already 0…1 of the scroll range: dividing it by the thumb's room, as this did before, put the light at the gauge's
/// end halfway down a list.)
static float list_level(fig_list_t *L)
{
    float pos = 0, size = 1, total = L->sl.pad_top + L->sl.pad_bottom;
    for (int i = 0; i < L->n; i++) total += L->h[i] + (i ? L->sl.spacing : 0);
    if (total <= L->sl.H + 0.5f) return -1;
    sl_indicator(&L->sl, &pos, &size);
    return pos;
}

float fig__list_level(fig_list_t *L) { return L ? list_level(L) : -1; }

// Touch gives the knob's light (design/os/leds.md, Components): a finger dragging a slider or scrolling a list lights the
// lights as the knob doing it would, through the same path (fig__leds_knob). Only the control a finger took
// (fig__touch_begin: a drag's start, a tap that sets) and only while it changes (held, or coasting from a fling, or
// springing to where the finger left it); at rest it lets go, and the light fades as the knob's does. A control that
// moves by itself (an app setting its value, the IMU driving it) never lights them. Private to the toolkit: apps call
// nothing.
void fig__touch_begin(void *ctl) { touchCtl = ctl; }
void fig__touch_lit(void *ctl, float level, bool value, bool changing)
{
    if (!ctl || ctl != touchCtl) return;
    if (!changing || !(level >= 0)) { touchCtl = NULL; return; }
    fig__leds_knob(0, level > 1 ? 1 : level, value, true);
}
// A control on the ring (the circular controls: the dot dial, the ring, the thermostat, the wheels, the slices) shows
// itself where it draws itself, not on the gauge: fig__ring_lit from its step each frame, a finger's change or the knob's
// alike. Its .rotary calls fig__ring_turn so the turn's own light (fig__leds_knob's) gives way to it.
static float fingerT = -100;                     // (s: fig_now's, as a float, a 16th of a second at worst after 11 days)
extern void fig__leds_ring(float head, float half, float level, float from, float len, uint32_t rgb);
static bool ringTurn;
static float ringTurnT = -100;
void fig__ring_turn(void *ctl) { touchCtl = ctl; ringTurn = true; ringTurnT = (float)fig_now(); }
void fig__ring_lit(void *ctl, float head, float half, float level, float from, float len, uint32_t rgb, bool changing)
{
    if (!ctl || ctl != touchCtl) return;
    if (!changing && (float)fig_now() - ringTurnT > 0.3f) { touchCtl = NULL; return; }   // (a turn at an end: a moment)
    fig__leds_ring(head, half, level, from, len, rgb);
}

/// The finger (os.c, each frame): whether it's on the glass, for what moves without a control to own it (a pager).
void fig__touch_finger(bool on) { if (on) fingerT = (float)fig_now(); }
/// A place a finger moves (fig_page_indicator: the pager's position), 0…1: while the finger is down and for the
/// second after it lifts (the page springing to where the swipe left it).
void fig__touch_place(float v)
{
    if ((float)fig_now() - fingerT > 1 || !(v >= 0)) return;
    fig__leds_knob(0, v > 1 ? 1 : v, false, true);
}
/// A list's step (list.c): a place on the gauge while a finger drags it or it coasts from a fling.
void fig__touch_list(fig_list_t *L, bool changing)
{
    if (L != touchCtl) return;
    fig__touch_lit(L, list_level(L), false, changing);
}

/// Detents read this frame: to whoever takes them. The OS's own layers first.
static int turns, rawD;
int fig__rotary_turns(void) { return turns; }
int fig_rotary_raw(void) { return rawD; }
int fig_rotary_for(int d, int steps) { return steps <= 20 && rawD ? rawD : d; }

// Acceleration (as Wear's rotary and a scroll wheel): a slow turn is one step a click; a fast one moves more. The speed
// is the knob's detents a second, smoothed over the last few frames that had any; a pause of 0.25 s or a change of
// direction starts again at one step a click. Steps a detent: 1 up to 8 detents a second, then rising by 0.2 per
// detent a second, to 5 (setting "knob.accel": 0 off, 1 as here, 2 twice as eager). Whole steps only: the fraction is
// kept for the next detent, so a fast spin's distance doesn't depend on how the frames cut it.
#include "settings.h"
#include "esp_timer.h"
#include <stdlib.h>
static float accelK = -1, rate, carry;
static int64_t lastT;
static int lastSign;
static int accelerate(int d)
{
    if (accelK < 0) {
        char v[8] = "";
        accelK = settings_get("knob.accel", v, sizeof v) ? (float)atof(v) : 1;
        if (accelK < 0 || accelK > 4) accelK = 1;
    }
    int64_t t = esp_timer_get_time();
    float gap = lastT ? (t - lastT) / 1e6f : 1;
    int sign = d > 0 ? 1 : -1, n = d * sign;
    lastT = t;
    if (gap > 0.25f || sign != lastSign) { rate = 0; carry = 0; }
    else {
        float inst = n / (gap > 0.012f ? gap : 0.012f);
        rate = rate > 0 ? rate * 0.5f + inst * 0.5f : inst;
    }
    lastSign = sign;
    if (accelK == 0) return d;
    float m = rate <= 8 ? 1 : 1 + (rate - 8) * 0.2f * accelK;
    if (m > 5) m = 5;
    float want = n * m + carry;
    int out = (int)want;
    carry = want - out;
    if (out < 1) out = 1;
    return out * sign;
}

void fig__rotary_input(int d)
{
    if (!d) return;
    turns += d < 0 ? -d : d;
    rawD = d;
    d = accelerate(d);
    level = -1; isValue = false; ringTurn = false;
    bool used = false;
    inTurn = true;
    const fig_screen_t *top = fig_nav_top();
    if (fig_dialog_any()) used = fig__dialog_rotary(d);
    else if (fig_menu_up()) used = fig__menu_rotary(d);
    else if (top && top->rotary && (passOn = false, top->rotary(d))) used = true;
    else if (top && top->rotary && !passOn) used = false;          // its end: a bump
    else {                                                          // (no .rotary, or it passed the turn on)
        offer_t *pick = NULL;
        for (int i = 0; i < nOffers; i++) if (offers[i].ctl == focus && (!offers[i].s || offers[i].s == top)) pick = &offers[i];
        if (!pick && list && (!listS || listS == top)) { used = list_turn(list, d); if (level < 0) { level = list_level(list); isValue = false; } }
        else {
            if (!pick) {
                int n = 0;
                for (int i = 0; i < nOffers; i++) if (!offers[i].s || offers[i].s == top) { pick = &offers[i]; n++; }
                if (n > 1) pick = &offers[0];          // several and none touched: the first the screen stepped
            }
            if (pick) { focus = pick->ctl; used = pick->fn(pick->ctl, d); }
        }
    }
    inTurn = false;
    if (ringTurn) { ringTurn = false; return; }                     // a control on the ring lights itself (fig__ring_lit)
    fig__leds_knob(d, level, isValue, used);
}
