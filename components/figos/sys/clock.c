// The time of day (fig_clock.h; design/os/time-setting.md). Without a retained RTC the clock counts
// from 1970 until SNTP (Wi-Fi), a computer on USB (`clock`, from figos-board serial) or the user (Settings › Date & time)
// sets it. ESP-IDF's system time keeps counting through a software reset (CONFIG_LIBC_TIME_SYSCALL_USE_RTC_HRT: the RTC
// timer and the boot time are in the RTC domain), so a restart keeps the time; what set it is kept beside it in RTC
// memory, so the OS can still say where it came from.
#include "esp_heap_caps.h"
#include "fig_clock.h"
#include "board.h"
#include "esp_log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "fig_os.h"
#ifndef HOST
#include "esp_attr.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#else
extern void host_wall_set(time_t t);
#endif

// ----- the zones: IANA names and tzdata's POSIX footers (2026). Quoted names (<-03>3) are written as letters (STD3):
// newlib's parser may lack the quoted form, and the names are never shown. figos-host sys-test checks each against the
// computer's tz database, hour by hour, 2026-11 to 2028. -----

static const fig_zone_t ZONES[] = {
    { "UTC", "UTC", "UTC0", FIG_REGION_UTC },
    { "Pacific/Honolulu", "Honolulu", "HST10", FIG_REGION_AMERICAS },
    { "America/Anchorage", "Anchorage", "AKST9AKDT,M3.2.0,M11.1.0", FIG_REGION_AMERICAS },
    { "America/Los_Angeles", "Los Angeles", "PST8PDT,M3.2.0,M11.1.0", FIG_REGION_AMERICAS },
    { "America/Vancouver", "Vancouver", "MST7", FIG_REGION_AMERICAS },
    { "America/Phoenix", "Phoenix", "MST7", FIG_REGION_AMERICAS },
    { "America/Denver", "Denver", "MST7MDT,M3.2.0,M11.1.0", FIG_REGION_AMERICAS },
    { "America/Edmonton", "Edmonton", "CST6", FIG_REGION_AMERICAS },
    { "America/Chicago", "Chicago", "CST6CDT,M3.2.0,M11.1.0", FIG_REGION_AMERICAS },
    { "America/Mexico_City", "Mexico City", "CST6", FIG_REGION_AMERICAS },
    { "America/New_York", "New York", "EST5EDT,M3.2.0,M11.1.0", FIG_REGION_AMERICAS },
    { "America/Toronto", "Toronto", "EST5EDT,M3.2.0,M11.1.0", FIG_REGION_AMERICAS },
    { "America/Halifax", "Halifax", "AST4ADT,M3.2.0,M11.1.0", FIG_REGION_AMERICAS },
    { "America/St_Johns", "St. John\xE2\x80\x99s", "NST3:30NDT,M3.2.0,M11.1.0", FIG_REGION_AMERICAS },
    { "America/Bogota", "Bogot\xC3\xA1", "STD5", FIG_REGION_AMERICAS },
    { "America/Lima", "Lima", "STD5", FIG_REGION_AMERICAS },
    { "America/Caracas", "Caracas", "STD4", FIG_REGION_AMERICAS },
    { "America/Santiago", "Santiago", "STD4DST,M9.1.6/24,M4.1.6/24", FIG_REGION_AMERICAS },
    { "America/Sao_Paulo", "S\xC3\xA3o Paulo", "STD3", FIG_REGION_AMERICAS },
    { "America/Argentina/Buenos_Aires", "Buenos Aires", "STD3", FIG_REGION_AMERICAS },
    { "Atlantic/Reykjavik", "Reykjav\xC3\xADk", "GMT0", FIG_REGION_EUROPE },
    { "Europe/London", "London", "GMT0BST,M3.5.0/1,M10.5.0", FIG_REGION_EUROPE },
    { "Europe/Dublin", "Dublin", "GMT0IST,M3.5.0/1,M10.5.0", FIG_REGION_EUROPE },
    { "Europe/Lisbon", "Lisbon", "WET0WEST,M3.5.0/1,M10.5.0", FIG_REGION_EUROPE },
    { "Europe/Madrid", "Madrid", "CET-1CEST,M3.5.0,M10.5.0/3", FIG_REGION_EUROPE },
    { "Europe/Paris", "Paris", "CET-1CEST,M3.5.0,M10.5.0/3", FIG_REGION_EUROPE },
    { "Europe/Brussels", "Brussels", "CET-1CEST,M3.5.0,M10.5.0/3", FIG_REGION_EUROPE },
    { "Europe/Amsterdam", "Amsterdam", "CET-1CEST,M3.5.0,M10.5.0/3", FIG_REGION_EUROPE },
    { "Europe/Berlin", "Berlin", "CET-1CEST,M3.5.0,M10.5.0/3", FIG_REGION_EUROPE },
    { "Europe/Zurich", "Zurich", "CET-1CEST,M3.5.0,M10.5.0/3", FIG_REGION_EUROPE },
    { "Europe/Rome", "Rome", "CET-1CEST,M3.5.0,M10.5.0/3", FIG_REGION_EUROPE },
    { "Europe/Stockholm", "Stockholm", "CET-1CEST,M3.5.0,M10.5.0/3", FIG_REGION_EUROPE },
    { "Europe/Warsaw", "Warsaw", "CET-1CEST,M3.5.0,M10.5.0/3", FIG_REGION_EUROPE },
    { "Europe/Athens", "Athens", "EET-2EEST,M3.5.0/3,M10.5.0/4", FIG_REGION_EUROPE },
    { "Europe/Helsinki", "Helsinki", "EET-2EEST,M3.5.0/3,M10.5.0/4", FIG_REGION_EUROPE },
    { "Europe/Kyiv", "Kyiv", "EET-2EEST,M3.5.0/3,M10.5.0/4", FIG_REGION_EUROPE },
    { "Europe/Istanbul", "Istanbul", "STD-3", FIG_REGION_EUROPE },
    { "Europe/Moscow", "Moscow", "MSK-3", FIG_REGION_EUROPE },
    { "Africa/Lagos", "Lagos", "WAT-1", FIG_REGION_AFRICA },
    { "Africa/Cairo", "Cairo", "EET-2EEST,M4.5.5/0,M10.5.4/24", FIG_REGION_AFRICA },
    { "Africa/Johannesburg", "Johannesburg", "SAST-2", FIG_REGION_AFRICA },
    { "Africa/Nairobi", "Nairobi", "EAT-3", FIG_REGION_AFRICA },
    { "Asia/Jerusalem", "Jerusalem", "IST-2IDT,M3.4.4/26,M10.5.0", FIG_REGION_AFRICA },
    { "Asia/Riyadh", "Riyadh", "STD-3", FIG_REGION_AFRICA },
    { "Asia/Dubai", "Dubai", "STD-4", FIG_REGION_AFRICA },
    { "Asia/Tehran", "Tehran", "STD-3:30", FIG_REGION_AFRICA },
    { "Asia/Karachi", "Karachi", "PKT-5", FIG_REGION_ASIA },
    { "Asia/Kolkata", "Kolkata", "IST-5:30", FIG_REGION_ASIA },
    { "Asia/Kathmandu", "Kathmandu", "STD-5:45", FIG_REGION_ASIA },
    { "Asia/Dhaka", "Dhaka", "STD-6", FIG_REGION_ASIA },
    { "Asia/Bangkok", "Bangkok", "STD-7", FIG_REGION_ASIA },
    { "Asia/Jakarta", "Jakarta", "WIB-7", FIG_REGION_ASIA },
    { "Asia/Ho_Chi_Minh", "Ho Chi Minh City", "STD-7", FIG_REGION_ASIA },
    { "Asia/Singapore", "Singapore", "STD-8", FIG_REGION_ASIA },
    { "Asia/Kuala_Lumpur", "Kuala Lumpur", "STD-8", FIG_REGION_ASIA },
    { "Asia/Hong_Kong", "Hong Kong", "HKT-8", FIG_REGION_ASIA },
    { "Asia/Shanghai", "Shanghai", "CST-8", FIG_REGION_ASIA },
    { "Asia/Taipei", "Taipei", "CST-8", FIG_REGION_ASIA },
    { "Asia/Manila", "Manila", "PST-8", FIG_REGION_ASIA },
    { "Asia/Seoul", "Seoul", "KST-9", FIG_REGION_ASIA },
    { "Asia/Tokyo", "Tokyo", "JST-9", FIG_REGION_ASIA },
    { "Australia/Perth", "Perth", "AWST-8", FIG_REGION_PACIFIC },
    { "Australia/Darwin", "Darwin", "ACST-9:30", FIG_REGION_PACIFIC },
    { "Australia/Adelaide", "Adelaide", "ACST-9:30ACDT,M10.1.0,M4.1.0/3", FIG_REGION_PACIFIC },
    { "Australia/Brisbane", "Brisbane", "AEST-10", FIG_REGION_PACIFIC },
    { "Australia/Sydney", "Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3", FIG_REGION_PACIFIC },
    { "Australia/Melbourne", "Melbourne", "AEST-10AEDT,M10.1.0,M4.1.0/3", FIG_REGION_PACIFIC },
    { "Australia/Hobart", "Hobart", "AEST-10AEDT,M10.1.0,M4.1.0/3", FIG_REGION_PACIFIC },
    { "Pacific/Auckland", "Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3", FIG_REGION_PACIFIC },
    { "Pacific/Fiji", "Fiji", "STD-12", FIG_REGION_PACIFIC },
};
#define NZONES (int)(sizeof ZONES / sizeof ZONES[0])
static const char *const REGION[FIG_REGION_N] = { "UTC", "Americas", "Europe", "Africa & Middle East", "Asia", "Australia & Pacific" };

int fig__zone_count(void) { return NZONES; }
const fig_zone_t *fig__zone_at(int i) { return i >= 0 && i < NZONES ? &ZONES[i] : NULL; }
const char *fig__zone_region_name(int r) { return r >= 0 && r < FIG_REGION_N ? REGION[r] : ""; }

// ----- the state -----

typedef struct { uint32_t magic; int32_t src; int64_t at; uint32_t sum; } kept_t;
#define KEPT_MAGIC 0x434C4B31u                       // "CLK1"
#ifndef HOST
static RTC_NOINIT_ATTR kept_t rk;                     // survives a software reset, not a power loss
#else
static kept_t rk;
#endif
static int src = FIG_CLOCK_UNSET, zoneIdx = -1;
static bool kept, h24, sntpWord;
static time_t setAt, lastKnown;
static double lastSave = -1e9;
static uint32_t ver;
static char *zoneOther;                               // a zone a computer gave that isn't in the table (PSRAM, 48 bytes)
static volatile bool synced;                          // SNTP's callback (lwIP's task) → the frame loop

static uint32_t kept_sum(const kept_t *k) { return (k->magic ^ (uint32_t)k->src ^ (uint32_t)k->at ^ (uint32_t)(k->at >> 32)) * 2654435761u; }
static void kept_write(void) { rk.magic = KEPT_MAGIC; rk.src = src; rk.at = setAt; rk.sum = kept_sum(&rk); }

bool fig__clock_known(void) { return time(NULL) >= FIG_CLOCK_MIN; }
int fig__clock_source(void) { return fig__clock_known() ? src : FIG_CLOCK_UNSET; }
bool fig__clock_kept(void) { return kept && fig__clock_known(); }
time_t fig__clock_set_at(void) { return setAt; }
time_t fig__clock_last(void) { return fig__clock_known() ? time(NULL) : lastKnown; }
uint32_t fig__clock_version(void) { return ver; }
bool fig__clock_24h(void) { return h24; }
void fig__clock_24h_set(bool on) { h24 = on; settings_set("clock.24", on ? "1" : "0"); ver++; }

static void save_last(void)
{
    time_t t = time(NULL);
    if (t < FIG_CLOCK_MIN) return;
    char b[24];
    snprintf(b, sizeof b, "%lld", (long long)t);
    settings_set("clock.last", b);
    lastKnown = t; lastSave = fig_now();
}

static void wall_set(time_t t)
{
#ifndef HOST
    struct timeval tv = { .tv_sec = t, .tv_usec = 0 };
    settimeofday(&tv, NULL);
#else
    host_wall_set(t);
#endif
}

static void rtc_update(time_t t)
{
#ifndef HOST
    if ((board_caps() & BOARD_CAP_RTC) && !board_rtc_write(t)) ESP_LOGW("clock", "RTC update failed");
#endif
}

void fig__clock_set(time_t t, int source)
{
    wall_set(t);
    rtc_update(t);
    src = source; setAt = t; kept = false; ver++;
    kept_write();
    save_last();
}

// ----- the zone -----

static void tz_apply(const char *posix)
{
    setenv("TZ", posix && posix[0] ? posix : "UTC0", 1);
    tzset();
    ver++;
}

static int zone_by_id(const char *id) { for (int i = 0; id && i < NZONES; i++) if (!strcmp(ZONES[i].id, id)) return i; return -1; }
static int zone_by_rule(const char *posix) { for (int i = 1; posix && i < NZONES; i++) if (!strcmp(ZONES[i].posix, posix)) return i; return -1; }

/// The zone from the settings: tz.id (an IANA name, chosen here or given by a computer) and tz (its POSIX rule).
static void zone_load(void)
{
    char id[48] = "", tz[48] = "";
    settings_get("tz.id", id, sizeof id);
    settings_get("tz", tz, sizeof tz);
    zoneIdx = zone_by_id(id);
    if (!zoneOther) zoneOther = heap_caps_calloc(1, 48, MALLOC_CAP_SPIRAM);
    if (zoneOther) zoneOther[0] = 0;
    if (zoneIdx >= 0 && !tz[0]) snprintf(tz, sizeof tz, "%s", ZONES[zoneIdx].posix);
    if (zoneIdx < 0 && id[0] && zoneOther) snprintf(zoneOther, 48, "%s", id);
    else if (zoneIdx < 0 && tz[0]) zoneIdx = zone_by_rule(tz);            // a rule from a computer, before names were kept
#ifdef HOST
    if (!id[0] && !tz[0]) return;                     // (the simulator's zone is the scenario's or the computer's)
#endif
    tz_apply(tz);
}

int fig__zone_current(void) { return zoneIdx; }
const char *fig__zone_name(void)
{
    if (zoneIdx >= 0) return ZONES[zoneIdx].city;
    if (zoneOther && zoneOther[0]) { const char *s = strrchr(zoneOther, '/'); return s ? s + 1 : zoneOther; }
    return "UTC";
}
void fig__zone_set(int i)
{
    if (i < 0 || i >= NZONES) return;
    // a time set by hand was the wall clock the user read, in whatever zone was set then: it stays that wall clock in
    // the new zone (the network's and the computer's are instants: they stay the same instant, the wall clock moves)
    struct tm wall;
    bool keepWall = fig__clock_now(&wall) && src == FIG_CLOCK_HAND;
    settings_set("tz.id", ZONES[i].id);
    settings_set("tz", ZONES[i].posix);
    zoneIdx = i; if (zoneOther) zoneOther[0] = 0;
    tz_apply(ZONES[i].posix);
    if (keepWall) {
        wall.tm_isdst = -1;
        time_t t = mktime(&wall), d = t - time(NULL);
        wall_set(t);
        rtc_update(t);
        if (setAt >= FIG_CLOCK_MIN) setAt += d;     // (when it was set: the same wall clock too)
        kept_write();
        save_last();
    }
}

/// The standard offset of a POSIX rule (seconds east of UTC) and whether it has daylight saving.
static int rule_offset(const char *p, bool *dst)
{
    while (*p && ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z'))) p++;
    int sg = 1;
    if (*p == '+') p++; else if (*p == '-') { sg = -1; p++; }
    int h = 0, m = 0;
    while (*p >= '0' && *p <= '9') h = h * 10 + *p++ - '0';
    if (*p == ':') { p++; while (*p >= '0' && *p <= '9') m = m * 10 + *p++ - '0'; }
    *dst = (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z');
    return -sg * (h * 3600 + m * 60);
}
void fig__zone_offset(const char *posix, char *out, size_t n)
{
    bool dst = false;
    int s = rule_offset(posix ? posix : "UTC0", &dst), a = abs(s);
    char o[16];
    if (!s) snprintf(o, sizeof o, "UTC");
    else if (a % 3600) snprintf(o, sizeof o, "UTC%s%d:%02d", s < 0 ? "\xE2\x88\x92" : "+", a / 3600, a % 3600 / 60);
    else snprintf(o, sizeof o, "UTC%s%d", s < 0 ? "\xE2\x88\x92" : "+", a / 3600);
    snprintf(out, n, dst ? "%s \xC2\xB7 daylight saving" : "%s", o);
}

// ----- formats -----

static const char *const MON[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
static const char *const DAY[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };

void fig__clock_hm(const struct tm *tm, char *out, size_t n, bool ampm)
{
    if (h24) { snprintf(out, n, "%02d:%02d", tm->tm_hour, tm->tm_min); return; }
    int h = tm->tm_hour % 12 ? tm->tm_hour % 12 : 12;
    if (ampm) snprintf(out, n, "%d:%02d %s", h, tm->tm_min, tm->tm_hour < 12 ? "AM" : "PM");
    else snprintf(out, n, "%d:%02d", h, tm->tm_min);
}
void fig__clock_date(const struct tm *tm, char *out, size_t n)
{
    snprintf(out, n, "%s %d %s %d", DAY[tm->tm_wday % 7], tm->tm_mday, MON[tm->tm_mon % 12], tm->tm_year + 1900);
}
bool fig__clock_now(struct tm *tm)
{
    time_t t = time(NULL);
    localtime_r(&t, tm);
    return t >= FIG_CLOCK_MIN;
}

// ----- the console: `clock` (the computer's time on USB) and `time` -----

// clock EPOCH [POSIX [IANA]]: the time from the computer on the USB port and its zone (figos-board serial sends them when
// it connects and when the board boots). A time within 2 s of a known one is left alone (SNTP's stays SNTP's). The zone
// is kept as the settings tz and tz.id.
static void cmd_clock(const char *a, const char *b)
{
    long long t = a ? atoll(a) : 0;
    if (t < FIG_CLOCK_MIN) { printf("@ERR clock EPOCH [TZ [IANA]] (seconds, UTC; the zone in POSIX form, its IANA name)\n"); return; }
    char tz[48] = "", id[48] = "";
    if (b) sscanf(b, "%47s %47s", tz, id);
    if (tz[0]) {
        char was[48] = "", wasId[48] = "";
        settings_get("tz", was, sizeof was);
        settings_get("tz.id", wasId, sizeof wasId);
        bool same = !strcmp(was, tz);
        if (!same) settings_set("tz", tz);
        if ((!same || id[0]) && strcmp(wasId, id)) settings_set("tz.id", id);   // (the same rule, no name: the name kept)
        zone_load();
#ifdef HOST
        tz_apply(tz);
#endif
    }
    time_t nowT = time(NULL);
    if (nowT >= FIG_CLOCK_MIN && llabs((long long)nowT - t) <= 2) { printf("@OK clock kept\n"); return; }
    fig__clock_set((time_t)t, FIG_CLOCK_COMPUTER);
    printf("@OK clock set\n");
}

static const char *const SRC_NAME[] = { "not set", "wifi", "computer", "hand", "rtc", "kept" };
static void cmd_time(const char *a, const char *b)
{
    char w[16] = "", rest[64] = "";
    if (a) {                                            // the board splits "set 2026-…" in two; a scenario doesn't
        const char *sp = strchr(a, ' ');
        snprintf(w, sizeof w, "%.*s", sp ? (int)(sp - a) : (int)strlen(a), a);
        if (sp) snprintf(rest, sizeof rest, "%s", sp + 1);
    }
    if (b && !rest[0]) snprintf(rest, sizeof rest, "%s", b);
    if (!strcmp(w, "unset")) {                          // as after a power loss: the clock from 1970 again
#ifndef HOST
        wall_set((time_t)(esp_timer_get_time() / 1000000));
#else
        host_wall_set((time_t)fig_now());
#endif
        src = FIG_CLOCK_UNSET; setAt = 0; kept = false; rk.magic = 0; ver++;
    } else if (!strcmp(w, "set")) {                     // set YYYY-MM-DD HH:MM, local, by hand
        struct tm tm = { 0 };
        if (sscanf(rest, "%d-%d-%d %d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min) != 5) { printf("@ERR time set YYYY-MM-DD HH:MM\n"); return; }
        tm.tm_year -= 1900; tm.tm_mon -= 1; tm.tm_isdst = -1;
        fig__clock_set(mktime(&tm), FIG_CLOCK_HAND);
    } else if (!strcmp(w, "24h")) fig__clock_24h_set(!strcmp(rest, "on"));
    else if (!strcmp(w, "zone")) {
        int i = zone_by_id(rest);
        if (i < 0) { printf("@ERR time zone: %s is not in the table\n", rest); return; }
        fig__zone_set(i);
#ifdef HOST
    } else if (!strcmp(w, "sync")) {                    // as SNTP's answer
        long long t = atoll(rest);
        if (t < FIG_CLOCK_MIN) t = 1792251420LL + (long long)fig_now();
        host_wall_set((time_t)t);
        synced = true;
    } else if (!strcmp(w, "kept")) {                    // as after a restart: what was set is kept
        if (time(NULL) < FIG_CLOCK_MIN) host_wall_set((time_t)(1792251420LL + (long long)fig_now()));
        if (src == FIG_CLOCK_UNSET) { src = FIG_CLOCK_WIFI; setAt = time(NULL) - 3600; }
        kept = true; ver++;
#endif
    } else if (w[0]) { printf("@ERR time [unset | set YYYY-MM-DD HH:MM | 24h on|off | zone IANA]\n"); return; }
    struct tm tm;
    char hm[16] = "", d[24] = "";
    if (fig__clock_now(&tm)) { fig__clock_hm(&tm, hm, sizeof hm, true); fig__clock_date(&tm, d, sizeof d); }
    printf("@OK time %s %s · %s%s · %s · %s\n", hm[0] ? hm : "-", d[0] ? d : "-", SRC_NAME[fig__clock_source()],
           fig__clock_kept() ? " (kept through a restart)" : "", fig__zone_name(), h24 ? "24h" : "12h");
}

#ifndef HOST
static void on_sntp(struct timeval *tv) { (void)tv; synced = true; }
#endif

void fig__clock_init(void)
{
    char b[24] = "";
    h24 = settings_get("clock.24", b, sizeof b) && b[0] == '1';
    if (settings_get("clock.last", b, sizeof b)) lastKnown = (time_t)atoll(b);
    zone_load();
    if (fig__clock_known()) {                           // the clock counts on from before a restart
        kept = true;
        if (rk.magic == KEPT_MAGIC && rk.sum == kept_sum(&rk) && rk.src > FIG_CLOCK_UNSET && rk.src < FIG_CLOCK_UNKNOWN) { src = rk.src; setAt = (time_t)rk.at; }
        else src = FIG_CLOCK_UNKNOWN;
    }
#ifdef HOST
    kept = false;                                     // (the simulator's clock is the harness's: shown as Wi-Fi's)
    src = FIG_CLOCK_WIFI; setAt = time(NULL);
#else
    time_t calendar;
    if (!fig__clock_known() && board_rtc_read(&calendar) && calendar >= FIG_CLOCK_MIN) {
        wall_set(calendar);
        src = FIG_CLOCK_RTC; setAt = calendar;
        kept_write();
    }
    esp_sntp_set_time_sync_notification_cb(on_sntp);
#endif
    fig_console_add("clock", cmd_clock);
    fig_console_add("time", cmd_time);
}

void fig__clock_step(void)
{
    if (synced) {
        synced = false;
        src = FIG_CLOCK_WIFI; setAt = time(NULL); kept = false; ver++;
        kept_write();
        rtc_update(setAt);
        save_last();
    }
    if (fig__clock_known() && fig_now() - lastSave >= 3600) save_last();
}
