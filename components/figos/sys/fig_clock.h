// The time of day (sys/clock.c; design/os/time-setting.md): where it came from and how sure it is, the time zone from a
// table built in (IANA names, POSIX rules: daylight saving with no network), 12/24 h, and the formats the OS's
// screens write it in. On boards without a retained RTC, after a power loss there is no time until Wi-Fi, a computer on USB or the
// user sets one. Not app API.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

/// A wall clock before this (2023-11-14) is no time: the clock counting from 1970 after power-on.
#define FIG_CLOCK_MIN 1700000000

enum { FIG_CLOCK_UNSET, FIG_CLOCK_WIFI, FIG_CLOCK_COMPUTER, FIG_CLOCK_HAND, FIG_CLOCK_RTC, FIG_CLOCK_UNKNOWN /* kept, no record */ };

/// Boot: the zone, what a restart kept, the console's `time` and `clock`.
void fig__clock_init(void);
/// Each frame: SNTP's word, the last known time saved once an hour.
void fig__clock_step(void);
/// time() is a real time now.
bool fig__clock_known(void);
/// FIG_CLOCK_*: who set it (FIG_CLOCK_UNSET when it isn't known).
int fig__clock_source(void);
/// It was set before the last restart and kept through it.
bool fig__clock_kept(void);
/// When it was set (the wall clock then; 0: not known).
time_t fig__clock_set_at(void);
/// The last wall time known (kept in the settings, through a power loss): where the pickers open. 0: none.
time_t fig__clock_last(void);
/// Set the clock (UTC seconds) as source: FIG_CLOCK_HAND from Settings, FIG_CLOCK_COMPUTER from `clock`.
void fig__clock_set(time_t t, int source);
/// Bumps whenever the state above changes (a screen rebuilds its lines).
uint32_t fig__clock_version(void);

bool fig__clock_24h(void);
void fig__clock_24h_set(bool on);

/// "7:30" (12 h; with ampm "7:30 PM") or "07:30" (24 h).
void fig__clock_hm(const struct tm *tm, char *out, size_t n, bool ampm);
/// "Sun 9 Nov 2026".
void fig__clock_date(const struct tm *tm, char *out, size_t n);
/// Now, local: false when there is no time.
bool fig__clock_now(struct tm *tm);

// ----- the zones -----

enum { FIG_REGION_UTC, FIG_REGION_AMERICAS, FIG_REGION_EUROPE, FIG_REGION_AFRICA, FIG_REGION_ASIA, FIG_REGION_PACIFIC, FIG_REGION_N };
typedef struct { const char *id, *city, *posix; uint8_t region; } fig_zone_t;
int fig__zone_count(void);
const fig_zone_t *fig__zone_at(int i);
const char *fig__zone_region_name(int r);
/// The chosen zone's index in the table, −1: none chosen (UTC) or one from a computer that isn't in it.
int fig__zone_current(void);
/// Its name for a line: the city, "UTC", or the IANA name a computer gave.
const char *fig__zone_name(void);
/// A zone chosen by hand (its rule applied now).
void fig__zone_set(int i);
/// "UTC−8 · daylight saving" from a POSIX rule.
void fig__zone_offset(const char *posix, char *out, size_t n);
