// What the device has, its knob and its lights (design/os/multi-size.md sections 3.5, 3.6 and D13).
//
// figOS runs on boards with different parts: the Waveshare 1.75C has two buttons, a motion sensor, a speaker, two mics
// and a battery; the Elecrow CrowPanel 1.28 has a knob (a rotary encoder that is also its one button) and five LEDs,
// and none of the others. The StopWatch has two app buttons, an IMU, a speaker and mic, battery, RTC and vibration.
// A missing part is a normal state: ask fig_has, and leave out what can't work.
#pragma once
#include <stdbool.h>
#include <stdint.h>

struct fig_app;

typedef enum {
    FIG_HW_TOUCH = 1 << 0,
    FIG_HW_TOP_BUTTON = 1 << 1,
    FIG_HW_BOTTOM_BUTTON = 1 << 2,
    FIG_HW_KNOB = 1 << 3,        // a rotary encoder (the CrowPanel's ring); its press is the top button
    FIG_HW_IMU = 1 << 4,         // fig_imu.h
    FIG_HW_SPEAKER = 1 << 5,     // fig_sfx makes a sound
    FIG_HW_MIC = 1 << 6,         // fig_mic_*, dictation
    FIG_HW_BATTERY = 1 << 7,
    FIG_HW_POWER_OFF = 1 << 8,
    FIG_HW_LEDS = 1 << 9,        // fig_leds_* below shows
    FIG_HW_RTC = 1 << 10,        // a retained calendar used by Date & time
    FIG_HW_VIBRATION = 1 << 11,  // haptic feedback for alerts
} fig_hw_t;

/// Whether the device has all of the parts in `hw` (FIG_HW_* or'ed).
bool fig_has(uint32_t hw);

/// Queue one vibration (up to 500 ms). A new pulse replaces the previous one, and 0 stops it.
/// Silent while recording, when Vibration is off, or on a board without a motor.
void fig_vibrate(unsigned ms);

// ----- the knob (rotary input, as Wear's crown) -----
//
// One detent is one step: a list moves one row, a slider one stop, a carousel one item, a dial one value. Who gets a
// turn, first to last: a dialog, quick settings, an open blind, the screen's .rotary (fig_nav.h), the control focused
// (the last one touched or turned), the screen's list, the only control on the screen. The toolkit's controls and lists
// offer themselves when they step; a control of an app's own offers itself with fig_rotary_offer in its screen's .step.

/// A control that takes the knob: turn(ctl, detents) is true when it used them (false: at its end, nothing to do).
typedef bool (*fig_rotary_fn)(void *ctl, int detents);
/// Offer `ctl` for the knob this frame (from the screen's .step; offered again each frame while it shows).
void fig_rotary_offer(void *ctl, fig_rotary_fn turn);
/// `ctl` has the knob now (a touch on it); the toolkit's controls call this from their press.
void fig_rotary_focus(void *ctl);
/// The value the knob is driving now, 0…1, for the lights (fig_rotary_offer's control after a turn); < 0: none.
void fig_rotary_level(float v);
/// This turn's detents as the knob gave them, without the OS's acceleration (from .rotary or a turn function): for a
/// control that wants every detent the same, as a game's spinner does.
int fig_rotary_raw(void);
/// The detents to apply for a control of `steps` steps: on a short range (20 or fewer: a few stops, levels, modes)
/// every click is one step however fast the turn (fig_rotary_raw); on a long one (a list, minutes, a fine value) the
/// accelerated d. Call it from a turn function or .rotary with the d it was given.
int fig_rotary_for(int d, int steps);
/// The colour the lights show this turn in (0xRRGGBB), instead of the app's: what the turn is choosing (Lamp's hue).
void fig_rotary_colour(uint32_t rgb);

// ----- the lights (the CrowPanel's five LEDs; nothing on a board without them) -----
//
// The OS shows on them what the knob does (a light that runs round with each detent, a gauge of the value it turns),
// a new notification (a pulse in its app's colour), notifications waiting while the screen is off (a slow glow), an
// alarm ringing (fig_leds_alert), and an app's ongoing activity's progress with the screen off. An app in front may
// light them itself: its colours win over the OS's ambient ones until it lets go (or leaves the front).

/// How many there are (0 without).
int fig_leds_count(void);
/// Where light i sits round the edge: radians clockwise from 12 o'clock (−1 for no such light). The CrowPanel's five
/// are 72° apart, light 0 at 108° and each next one 72° anticlockwise (measured against the glass). Ask
/// this; never assume an order or a place.
float fig_leds_angle(int i);
/// The app's own colours (n × 0xRRGGBB, n ≤ fig_leds_count), shown while one of its screens is on top; NULL lets go.
/// The values are perceptual: the OS sends each channel as v^2.2, so 0x808080 looks half as bright as 0xFFFFFF, and
/// two lights crossfaded value by value dip in the middle. For light that moves round the ring use the shapes below.
void fig_leds_set(const struct fig_app *app, const uint32_t *rgb, int n);

// ----- light round the ring: points and arcs, added as light (design/os/leds.md) -----
//
// The lights sit round the edge (fig_leds_angle), not in a row. To put light at a place on the ring, or an object with
// a width (a paddle, a hand, a selection), describe it here and the OS works out each light: it adds the shapes in
// physical light, encodes the sum once with its gamma, and shows it as the app's lights (as fig_leds_set: the app owns
// them while one of its screens is on top; fig_leds_set(app, NULL, 0) lets go). A point between two lights is shared
// between them so their light adds up to the same as one light: no dip, and its middle moves evenly with the angle.
//
//     fig_leds_begin(&APP);                                     // each frame the picture changes (in .step)
//     fig_leds_arc(&APP, padA, 0.42f, hex_of(th->primary), 1);  // a paddle 0.84 rad wide
//     fig_leds_point(&APP, lostA, hex_of(th->error), lostK);   // and a mark where a ball went out
//
// Angles are radians clockwise from 12 o'clock (as fig_leds_angle); `rgb` 0xRRGGBB and `level` 0…1 are perceptual, as
// fig_leds_set's values (level 0.5 looks half as bright). The picture shows from the end of the frame until the next
// fig_leds_begin; nothing runs for it in between.

/// Starts the app's picture again: all lights dark, the app's own. The shapes after it add to it.
void fig_leds_begin(const struct fig_app *app);
/// A point of light at `angle`: on a light's place that light alone; between two, shared so the two add up to one light.
void fig_leds_point(const struct fig_app *app, float angle, uint32_t rgb, float level);
/// An arc of light from angle − half_width to angle + half_width: the point spread evenly along it, so it gives the same
/// light in all as a point wherever it is (a wide arc lights more lights, each less).
void fig_leds_arc(const struct fig_app *app, float angle, float half_width, uint32_t rgb, float level);
/// Where a light shown at `shown` should be after dt s on its way to `target` (radians): the short way round, most of
/// the way in ~70 ms (an exponential, 14/s), so a knob's 12° click glides instead of jumping. Keep the shown angle in
/// the app and draw the shapes at it.
float fig_leds_glide(float shown, float target, float dt);
/// One colour on every light, `level` 0…1 (an app's lamp, a phase's colour).
void fig_leds_fill(const struct fig_app *app, uint32_t rgb, float level);
/// An alert that needs the user (an alarm ringing, a timer done): every light pulses in `rgb` until fig_leds_alert_end,
/// a press or a touch. It shows also with the screen off, and with no speaker it is how the device rings.
void fig_leds_alert(const struct fig_app *app, uint32_t rgb);
void fig_leds_alert_end(const struct fig_app *app);
/// One short flash in `rgb` (a score, a match, a done): it fades in ~0.6 s.
void fig_leds_flash(const struct fig_app *app, uint32_t rgb);

/// A light that stays on (a lamp): with the screen off too, and while other apps are in front (under their lights and
/// the OS's). The OS animates the effect itself, so nothing of the app runs for it. level 0 turns it off.
typedef enum { FIG_LEDS_STEADY, FIG_LEDS_BREATHE, FIG_LEDS_CANDLE, FIG_LEDS_RAINBOW, FIG_LEDS_COMET } fig_leds_effect_t;
void fig_leds_lamp(const struct fig_app *app, uint32_t rgb, float level, fig_leds_effect_t fx);
