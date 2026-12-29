// Standalone host test of the StopWatch's register conversions.
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include "../../components/figos/core/stopwatch_data.h"

int main(void)
{
    int x, y;
    assert(sw_touch((uint8_t[]){1, 0x81, 209, 0, 0}, &x, &y) && x == 465 && y == 0);
    assert(sw_touch((uint8_t[]){1, 0, 0, 1, 209}, &x, &y) && x == 0 && y == 465);
    assert(!sw_touch((uint8_t[]){1, 0x40, 100, 0, 50}, &x, &y));
    assert(!sw_touch((uint8_t[]){1, 0x01, 210, 0, 50}, &x, &y));
    assert(!sw_touch((uint8_t[5]){0}, &x, &y));
    sw_finger_t finger = { .id = -1 };
    uint8_t report[15] = { 0x16, 29, 0, 0x12, 0, 2, 0xab, 6, 8, 9, 0x34 };
    assert(sw_report(&finger, report) && finger.id == 1 && finger.x == 465 && finger.y == 2);
    report[0] = 6; report[7] = 0x16;
    assert(sw_report(&finger, report) && finger.id == 1 && finger.x == 131 && finger.y == 148);
    report[5] = 1;
    assert(sw_report(&finger, report) && finger.id == -2);
    report[6] = 0;
    assert(!sw_report(&finger, report) && finger.id == -2);
    report[6] = 0xab; report[5] = 0;
    assert(sw_report(&finger, report) && finger.id == -1);
    assert(sw_percent(0) == -1 && sw_percent(3200) == 0 && sw_percent(3750) == 50 && sw_percent(4220) == 100);
    sw_gauge_t gauge = sw_filter((sw_gauge_t){0}, 5, 0, 3900);
    assert(gauge.mv == 3900 && !sw_due(gauge, 5, 999) && sw_due(gauge, 5, 1000));
    gauge = sw_filter(gauge, 5, 1000, 3980);
    assert(gauge.mv == 3910 && sw_due(gauge, 4, 1010));
    assert(sw_filter(gauge, 4, 1010, 3800).mv == 3800);
    assert(sw_filter(gauge, 5, 10000, 3800).mv == 3800);
    assert(sw_filter(gauge, 5, 2000, 0).mv == 0);
    float a[3], g[3];
    sw_motion((uint8_t[]){0, 32, 0, 224, 0, 0, 0, 128, 0, 64, 0, 0}, a, g);
    assert(a[0] == 1 && a[1] == -1 && a[2] == 0 && g[0] == -2000 && g[1] == 1000 && g[2] == 0);
    time_t back;
    uint8_t cal[7];
    for (time_t t = 946684800; t < 4102444800LL; t += 86400) {
        assert(sw_calendar_encode(t + 86399, cal));
        assert(sw_calendar(cal, &back) && back == t + 86399);
        assert(cal[3] && !(cal[3] & (cal[3] - 1)));
    }
    assert(!sw_calendar_encode(4102444800LL, cal));
    assert(!sw_calendar((uint8_t[]){0,0,0,1,0x29,2,0x25}, &back));
    assert(!sw_calendar((uint8_t[]){0x1a,0,0,1,0x29,2,0x24}, &back));
    assert(!sw_calendar((uint8_t[]){0,0,0x24,1,0x29,2,0x24}, &back));
    puts("StopWatch: touch, battery, motion and 36525 UTC dates passed");
}
