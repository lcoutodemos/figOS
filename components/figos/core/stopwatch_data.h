// Wire formats used by the C152 board and tools/board/test_stopwatch.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

static inline int sw_u16(const uint8_t *p) { return p[0] | p[1] << 8; }

// The factory demo reads CST820B in panel coordinates. Ignore up/reserved events and invalid samples.
static inline bool sw_touch(const uint8_t b[5], int *x, int *y)
{
    if (b[0] != 1 || (b[1] & 0x40)) return false;
    int px = ((b[1] & 15) << 8) | b[2], py = ((b[3] & 15) << 8) | b[4];
    if (px >= 466 || py >= 466) return false;
    *x = px; *y = py;
    return true;
}

// The v1.1 CST9217 reports two contacts in 15 bytes. Follow the first finger by id, even if the
// slots swap. If it lifts before the other, finish the gesture and wait for an empty report.
typedef struct { int id, x, y; } sw_finger_t;       // id -1 idle, -2 waiting for release
static inline bool sw_report(sw_finger_t *p, const uint8_t b[15])
{
    if (b[6] != 0xab || b[0] == 0xab || (b[5] & 127) > 2) return false;
    sw_finger_t next = { .id = -1 };
    for (int i = 0; i < (b[5] & 127); i++) {
        const uint8_t *c = b + 7 * i;
        int id = c[0] >> 4, x = c[1] << 4 | c[3] >> 4, y = c[2] << 4 | (c[3] & 15);
        if ((c[0] & 15) != 6 || id > 1 || x >= 466 || y >= 466) continue;
        if (p->id == -1 || p->id == id) { next = (sw_finger_t){ id, x, y }; break; }
        next.id = -2;
    }
    *p = next;
    return true;
}

static inline void sw_motion(const uint8_t b[12], float a[3], float g[3])
{
    for (int i = 0; i < 3; i++) {
        a[i] = (int16_t)sw_u16(b + i * 2) * (4.0f / 32768);
        g[i] = (int16_t)sw_u16(b + 6 + i * 2) * (2000.0f / 32768);
    }
}

// As in M5StopWatch-UserDemo's hal_pmic.cpp. Voltage under load is only an estimate of charge.
static inline int sw_percent(int mv)
{
    if (mv <= 0) return -1;
    return mv <= 3300 ? 0 : mv >= 4200 ? 100 : (mv - 3300) / 9;
}

// Match the factory HAL's one-second, 7:1 voltage filter without a polling task that wakes the CPU.
// Refresh immediately after a cable change or a long sleep. The console can still read raw millivolts.
typedef struct { int mv; uint8_t source; uint32_t at; } sw_gauge_t;
static inline bool sw_due(sw_gauge_t g, uint8_t src, uint32_t now)
{
    return !g.mv || g.source != src || now - g.at >= 1000;
}

static inline sw_gauge_t sw_filter(sw_gauge_t g, uint8_t src, uint32_t now, int mv)
{
    if (g.mv && mv && g.source == src && now - g.at < 8000) mv = (7 * g.mv + mv + 4) / 8;
    return (sw_gauge_t){ mv, src, now };
}

static inline int sw_bcd(uint8_t v)
{
    return (v & 15) > 9 || v > 0x99 ? -1 : (v >> 4) * 10 + (v & 15);
}

static inline uint8_t sw_encode(int n) { return ((n / 10) << 4) | (n % 10); }

// RX8130CE calendar in UTC. No process-wide TZ change on the frame or console task.
// 2000 to 2099 includes 25 leap years. Validate the date before trusting a retained RTC.
static inline bool sw_calendar(const uint8_t b[7], time_t *out)
{
    int sec = sw_bcd(b[0] & 0x7f), min = sw_bcd(b[1] & 0x7f), hour = sw_bcd(b[2] & 0x3f);
    int day = sw_bcd(b[4] & 0x3f), mon = sw_bcd(b[5] & 0x1f), year = sw_bcd(b[6]);
    if (sec < 0 || sec > 59 || min < 0 || min > 59 || hour < 0 || hour > 23 ||
        year < 0 || mon < 1 || mon > 12 || day < 1) return false;
    static const int before[] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365 };
    bool leap = year % 4 == 0;
    if (day > before[mon] - before[mon - 1] + (mon == 2 && leap)) return false;
    int days = year * 365 + (year + 3) / 4 + before[mon - 1] + (mon > 2 && leap) + day - 1;
    *out = 946684800LL + days * 86400LL + hour * 3600 + min * 60 + sec;
    return true;
}

static inline bool sw_calendar_encode(time_t t, uint8_t b[7])
{
    struct tm tm;
    if (!gmtime_r(&t, &tm) || tm.tm_year < 100 || tm.tm_year > 199) return false;
    b[0] = sw_encode(tm.tm_sec); b[1] = sw_encode(tm.tm_min); b[2] = sw_encode(tm.tm_hour);
    b[3] = 1u << tm.tm_wday; b[4] = sw_encode(tm.tm_mday);
    b[5] = sw_encode(tm.tm_mon + 1); b[6] = sw_encode(tm.tm_year - 100);
    return true;
}
