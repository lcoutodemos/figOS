// The mics and the speaker, both at 16 kHz mono 16-bit (the codecs run two channels; the mic channels are averaged on dual-mic boards and the
// speaker gets the same sample on both).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// The shell's short sounds: click 1400 Hz 25 ms; start 660 + 990 Hz; success 740 +
/// 1110 Hz; failure 300 + 220 Hz; armed tick 1800 Hz 20 ms; notify 880 + 880 Hz. Queued to one task; dropped while recording or while a
/// reply plays. The speaker's volume scales them.
/// alarm: 1046 + 1319 + 1568 Hz, a rising chime for something that ended (Pomodoro's phase change).
typedef enum { FIG_SFX_CLICK, FIG_SFX_START, FIG_SFX_SUCCESS, FIG_SFX_FAILURE, FIG_SFX_ARMED, FIG_SFX_NOTIFY, FIG_SFX_ALARM, FIG_SFX_COUNT } fig_sfx_t;
void fig_sfx(fig_sfx_t kind);
/// The same at a gain (0.25…2.5 of the usual level; the speaker's volume still scales it): a sound that
/// escalates (for example, an alarm repeated louder). Alerts can also vibrate on boards with a motor.
void fig_sfx_gain(fig_sfx_t kind, float gain);
