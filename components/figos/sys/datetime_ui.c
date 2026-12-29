// Settings › Date & time (design/os/time-setting.md): the time's state and how sure it is, the time and date pickers
// (Wear OS M3's TimePicker and DatePicker on figOS's twin wheels, the third column as the top bar's capsule, the
// EdgeButton to set), the time zone from the table built in (sys/clock.c), 12/24 h.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "fig_os.h"
#include "fig_clock.h"
#include "fig_hw.h"
#include "esp_heap_caps.h"
#include "fig_circular.h"
#include "fig_list.h"
#include "figos.h"
#include "widgets.h"

extern void fig__nav_back_to(const fig_screen_t *s);
extern const fig_screen_t FIG_SCREEN_DATETIME, FIG_SCREEN_SET_TIME, FIG_SCREEN_SET_DATE, FIG_SCREEN_TZ_REGIONS, FIG_SCREEN_TZ_ZONES;

#define YEAR0 2024
#define NYEARS 17                       // 2024…2040
#define MAXR 24

static const char *const MON[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

// ----- a list of rows (the Settings screens' look): a header, a card of facts, buttons, radio rows -----

enum { K_BUTTON, K_CARD };
typedef struct {
    fig_list_t L;
    fig_button_t b[MAXR];
    int kind[MAXR];
    char label[MAXR][48], sub[MAXR][48];
    const char *head;
} rows_t;

/// Everything the screens keep, in PSRAM (internal RAM is the network's).
typedef struct {
    rows_t dt, rg, zn;                  // Date & time, the regions, a region's zones
    char big[24], date[48], facts[240]; // the card
    uint32_t ver; int minute;
    // the pickers
    fig_wheels_t tw, dw;
    int hh, mm, pm, day, mon, year;
    bool timeDone, dateDone;            // a part set in the other picker, on the way (the time unknown: Next)
    bool h24;
    // the zones
    int region, rowZone[MAXR];
    double pickT;
    fig_top_bar_t tbar, dbar;           // the pickers' capsules
    char yearLabel[NYEARS][12], ylab[12];
} dt_t;
static dt_t *D;
static bool alloc(void) { if (!D) D = heap_caps_calloc(1, sizeof *D, MALLOC_CAP_SPIRAM); return D != NULL; }

static void card_draw(const fig_xf_t *f, float a, float w, float h, float r)
{
    const fig_theme_t *th = fig_theme();
    bool known = fig__clock_known();
    fig_rrect(f, 0, 0, w, h, r, th->surfaceContainer, a);
    float y = 22;
    const fig_text_style_t *big = known ? &FIG_TYPE_NUMERAL_SMALL : &FIG_TYPE_TITLE_LARGE;
    fig_text(big, D->big, f, 28, y, known ? th->onSurface : th->tertiary, a);
    y += big->line + 4;
    if (D->date[0]) { fig_text(&FIG_TYPE_BODY_LARGE, D->date, f, 28, y, th->onSurface, a); y += FIG_TYPE_BODY_LARGE.line + 6; }
    fig_layer(fig_text_layer(&FIG_TYPE_BODY_SMALL, D->facts, w - 56, 6, FIG_TEXT_LEFT), f, 28, y, th->onSurfaceVariant, a);
}
static float card_h(float w)
{
    bool known = fig__clock_known();
    const fig_text_layer_t *l = fig_text_layer(&FIG_TYPE_BODY_SMALL, D->facts, w - 56, 6, FIG_TEXT_LEFT);
    return 22 + (known ? FIG_TYPE_NUMERAL_SMALL.line : FIG_TYPE_TITLE_LARGE.line) + 4 + (D->date[0] ? FIG_TYPE_BODY_LARGE.line + 6 : 0)
           + (l ? l->box_h : 40) + 26;
}

static void rows_item(fig_list_t *L, int i, const fig_xf_t *f, float a, float w, float h, float r, bool pressed)
{
    rows_t *R = L->ctx;
    if (i == 0) { fig_list_header(f, a, R->head, w / 2, 32); return; }
    if (R->kind[i] == K_CARD) { card_draw(f, a, w, h, r); return; }
    fig_button_draw(f, a, &R->b[i], 0, 0, w, h, r, 1, pressed);
}
static void rows_heights(rows_t *R)
{
    R->L.h[0] = FIG_LIST_HEADER_H; R->L.w[0] = FIG_LIST_HEADER_W; R->L.r0[0] = 0;
    for (int i = 1; i < R->L.n; i++) {
        R->L.w[i] = FIG_ROW_W; R->L.r0[i] = FIG_RADIUS_L;
        R->L.h[i] = (int16_t)(R->kind[i] == K_CARD ? card_h(414) : fig_button_height(&R->b[i], FIG_ROW_W));
    }
}
static void rows_layout(rows_t *R, int n)
{
    R->L.n = n; R->L.draw = rows_item; R->L.ctx = R;
    rows_heights(R);
    fig_list_reset(&R->L, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, false);
}
static int rows_add(rows_t *R, int kind, const char *label, const char *sub, int icon)
{
    int i = R->L.n++;
    R->kind[i] = kind;
    snprintf(R->label[i], sizeof R->label[i], "%s", label ? label : "");
    snprintf(R->sub[i], sizeof R->sub[i], "%s", sub ? sub : "");
    R->b[i] = (fig_button_t){ .icon = icon, .label = R->label[i], .sub = sub ? R->sub[i] : NULL, .trailing = FIG_TRAIL_NONE };
    return i;
}

// ----- Date & time -----

enum { ROW_CARD = 1, ROW_TIME, ROW_DATE, ROW_ZONE, ROW_24H, ROWS_DT };

static void zone_line(char *out, size_t n)
{
    int z = fig__zone_current();
    if (z > 0) {
        char o[40];
        fig__zone_offset(fig__zone_at(z)->posix, o, sizeof o);
        char *dot = strstr(o, " \xC2\xB7");            // (the row: the offset alone)
        if (dot) *dot = 0;
        snprintf(out, n, "%s \xC2\xB7 %s", fig__zone_name(), o);
    } else if (z == 0) snprintf(out, n, "UTC");
    else if (strcmp(fig__zone_name(), "UTC")) snprintf(out, n, "%s", fig__zone_name());
    else snprintf(out, n, "UTC \xC2\xB7 none chosen");
}

/// The card's lines and the rows' values, from the clock's state now.
static void dt_fill(void)
{
    rows_t *R = &D->dt;
    struct tm tm;
    bool known = fig__clock_now(&tm);
    char hm[16] = "", when[16] = "";
    if (known) { fig__clock_hm(&tm, hm, sizeof hm, true); fig__clock_date(&tm, D->date, sizeof D->date); }
    else D->date[0] = 0;
    snprintf(D->big, sizeof D->big, "%s", known ? hm : "Not set");
    time_t at = fig__clock_set_at();
    if (at >= FIG_CLOCK_MIN) { struct tm st; localtime_r(&at, &st); fig__clock_hm(&st, when, sizeof when, true); }
    bool k = fig__clock_kept();
    const char *kept = k ? "Kept through a restart. " : "", *POWER = k ? " A power loss clears it." : " A restart keeps it; a power loss clears it.";
    bool rtc = fig_has(FIG_HW_RTC);
    if (rtc) POWER = " The built-in clock keeps time on battery.";
    switch (fig__clock_source()) {
    case FIG_CLOCK_RTC: snprintf(D->facts, sizeof D->facts, "From the built-in clock. Wi-Fi checks the time when it connects."); break;
    case FIG_CLOCK_WIFI: snprintf(D->facts, sizeof D->facts, "%sFrom the internet over Wi-Fi, checked every hour.%s", kept, POWER); break;
    case FIG_CLOCK_COMPUTER: snprintf(D->facts, sizeof D->facts, "%sFrom the computer on USB. Wi-Fi replaces it when it connects.%s", kept, POWER); break;
    case FIG_CLOCK_HAND: snprintf(D->facts, sizeof D->facts, "%sSet by hand at %s. It can drift; Wi-Fi replaces it when it connects.%s", kept, when, POWER); break;
    case FIG_CLOCK_UNKNOWN: snprintf(D->facts, sizeof D->facts, "Kept through a restart.%s", POWER); break;
    default: snprintf(D->facts, sizeof D->facts, "%s", rtc ? "The built-in clock needs setting. Connect to Wi-Fi or set the time below." :
                      "This device has no clock battery, so a power loss clears the time. Wi-Fi sets it again, or set it below.");
    }
    snprintf(R->sub[ROW_TIME], sizeof R->sub[ROW_TIME], "%s", known ? hm : "Not set");
    snprintf(R->sub[ROW_DATE], sizeof R->sub[ROW_DATE], "%s", known ? D->date : "Not set");
    R->b[ROW_TIME].sub_role = R->b[ROW_DATE].sub_role = known ? 0 : 1;
    zone_line(R->sub[ROW_ZONE], sizeof R->sub[ROW_ZONE]);
    bool on = fig__clock_24h();
    R->b[ROW_24H].trailing = on ? FIG_TRAIL_SWITCH_ON : FIG_TRAIL_SWITCH_OFF;
    D->ver = fig__clock_version(); D->minute = known ? tm.tm_hour * 60 + tm.tm_min : -1;
}

static void dt_enter(void)
{
    if (!alloc()) return;
    rows_t *R = &D->dt;
    memset(R, 0, sizeof *R);
    R->head = "Date & time";
    R->L.n = 1;
    rows_add(R, K_CARD, NULL, NULL, -1);
    rows_add(R, K_BUTTON, "Time", "", -1);
    rows_add(R, K_BUTTON, "Date", "", -1);
    rows_add(R, K_BUTTON, "Time zone", "", -1);
    rows_add(R, K_BUTTON, "24-hour clock", NULL, -1);
    dt_fill();
    rows_layout(R, ROWS_DT);
}
static void dt_step(float dt)
{
    if (!D) return;
    struct tm tm;
    bool known = fig__clock_now(&tm);
    if (D->ver != fig__clock_version() || D->minute != (known ? tm.tm_hour * 60 + tm.tm_min : -1)) { dt_fill(); rows_heights(&D->dt); }
    fig_list_step(&D->dt.L, dt);
}
static void dt_draw(const fig_xf_t *f, float a) { if (D) fig_list_draw(&D->dt.L, f, a); }
static void dt_press(float x, float y, bool d) { if (D) fig_list_press(&D->dt.L, x, y, d); }
static void dt_tap(float x, float y)
{
    int i = D ? fig_list_hit(&D->dt.L, x, y) : -1;
    if (i < ROW_TIME) return;
    fig_sfx(FIG_SFX_CLICK);
    D->timeDone = D->dateDone = false;
    if (i == ROW_TIME) fig_nav_push(&FIG_SCREEN_SET_TIME, FIG_ENTER_PUSH);
    else if (i == ROW_DATE) fig_nav_push(&FIG_SCREEN_SET_DATE, FIG_ENTER_PUSH);
    else if (i == ROW_ZONE) fig_nav_push(&FIG_SCREEN_TZ_REGIONS, FIG_ENTER_PUSH);
    else if (i == ROW_24H) { fig__clock_24h_set(!fig__clock_24h()); dt_fill(); }
}
static bool dt_drag(int p, int axis, float dx, float dy, float v) { return D && fig_list_drag(&D->dt.L, p, axis, dy); }
const fig_screen_t FIG_SCREEN_DATETIME = { .name = "date & time", .time = true, .enter = dt_enter, .step = dt_step, .draw = dt_draw,
                                           .press = dt_press, .tap = dt_tap, .drag = dt_drag };

/// Settings' row line: "7:30 PM · Wi-Fi", or "Not set".
void fig__datetime_row_line(char *out, size_t n)
{
    struct tm tm;
    if (!fig__clock_now(&tm)) { snprintf(out, n, "Not set"); return; }
    char hm[16];
    fig__clock_hm(&tm, hm, sizeof hm, true);
    static const char *const SRC[] = { "", "Wi-Fi", "Computer", "By hand", "Clock", "Kept" };
    int s = fig__clock_source();
    snprintf(out, n, "%s \xC2\xB7 %s", hm, SRC[s >= 0 && s <= FIG_CLOCK_UNKNOWN ? s : 0]);
}

// ----- the pickers -----

/// Where the pickers open: the time now, the last known one (through a power loss), or noon on the firmware's date.
static struct tm picker_start(void)
{
    struct tm tm;
    time_t t = fig__clock_last();
    if (t >= FIG_CLOCK_MIN) { localtime_r(&t, &tm); return tm; }
    memset(&tm, 0, sizeof tm);
    char m[4] = "";
    int d = 1, y = 2026;
    sscanf(__DATE__, "%3s %d %d", m, &d, &y);
    for (int i = 0; i < 12; i++) if (!strcmp(m, MON[i])) tm.tm_mon = i;
    tm.tm_year = y - 1900; tm.tm_mday = d; tm.tm_hour = 12;
    return tm;
}
static int days_in(int mon, int year)
{
    static const int N[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return mon == 1 && leap ? 29 : N[mon % 12];
}
static int hour24(void) { return D->h24 ? D->hh : D->hh % 12 + (D->pm ? 12 : 0); }

/// Both parts known (the clock's, or the other picker's): set it, and back to Date & time.
static void commit(void)
{
    struct tm now;
    bool known = fig__clock_now(&now);
    struct tm tm = known ? now : picker_start();
    if (D->timeDone || fig_nav_on_stack(&FIG_SCREEN_SET_TIME)) { tm.tm_hour = hour24(); tm.tm_min = D->mm; tm.tm_sec = 0; }
    if (D->dateDone || fig_nav_on_stack(&FIG_SCREEN_SET_DATE)) {
        tm.tm_year = D->year - 1900; tm.tm_mon = D->mon;
        int dm = days_in(D->mon, D->year);
        tm.tm_mday = D->day + 1 > dm ? dm : D->day + 1;
    }
    tm.tm_isdst = -1;
    fig__clock_set(mktime(&tm), FIG_CLOCK_HAND);
    fig_sfx(FIG_SFX_SUCCESS);
    D->timeDone = D->dateDone = false;
    fig__nav_back_to(&FIG_SCREEN_DATETIME);
}

static void wheels_fade(fig_wheels_t *w) { w->top_fade = 96; w->bottom_fade = 318; }

// the time: hours left (00–23, or 12, 1 … 11 with AM/PM as the capsule), minutes right

static void time_label(int side, int k, char *out, int n, void *ctx)
{
    if (side == 1 || D->h24) snprintf(out, n, "%02d", k);
    else snprintf(out, n, "%d", k ? k : 12);
}
static int ampm_count(void) { return 2; }
static void ampm_item(int i, fig_menu_item_t *o) { o->label = i ? "PM" : "AM"; o->icon = -1; o->checked = D && D->pm == i; }
static void ampm_pick(int i) { if (D) D->pm = i; }
static const fig_menu_t AMPM = { .title = "AM or PM", .count = ampm_count, .item = ampm_item, .pick = ampm_pick };
static const fig_top_bar_t *time_bar(void)
{
    if (!D || D->h24) return NULL;
    fig_top_bar_t *b = &D->tbar;
    *b = (fig_top_bar_t){ .n = 1, .slot = { { .kind = FIG_SLOT_BLIND, .icon = -1, .label = D->pm ? "PM" : "AM", .a11y = "AM or PM", .menu = &AMPM } } };
    return b;
}
static void time_enter(void)
{
    if (!alloc()) return;
    D->h24 = fig__clock_24h();
    if (!D->timeDone) {
        struct tm tm = picker_start();
        D->pm = tm.tm_hour >= 12;
        D->hh = D->h24 ? tm.tm_hour : tm.tm_hour % 12;
        D->mm = tm.tm_min;
    }
    D->tw = (fig_wheels_t){ .w = { { .n = D->h24 ? 24 : 12, .cyclic = true, .value = &D->hh }, { .n = 60, .cyclic = true, .value = &D->mm } },
                            .label = time_label };
    wheels_fade(&D->tw);
    fig_wheels_init(&D->tw);
}
static void time_step(float dt) { if (D) fig_wheels_step(&D->tw, dt); }
static void title(const fig_xf_t *f, float a, const char *s)
{
    const fig_theme_t *th = fig_theme();
    fig_text_c(&FIG_TYPE_TITLE_MEDIUM, s, f, 233, 60, th->onSurface, a);
}
static void time_draw(const fig_xf_t *f, float a) { if (D && D->h24) title(f, a, "Time"); }
static void time_moving(const fig_xf_t *f, float a) { if (D) fig_wheels_draw(f, a, &D->tw); }
static bool time_box(int b[4]) { return D && fig_wheels_moving_box(&D->tw, b); }
static void time_press(float x, float y, bool d) { if (D) fig_wheels_press(&D->tw, x, y, d); }
static void time_tap(float x, float y) { if (D) fig_wheels_tap(&D->tw, x, y); }
static bool time_drag(int p, int axis, float dx, float dy, float v) { return D && fig_wheels_drag(&D->tw, p, axis, dx, dy, v); }
/// Next while the date isn't known (and wasn't set on the way here), else Set.
static bool time_next(void) { return !fig__clock_known() && !D->dateDone; }
static const char *time_edge(int *icon, bool *tonal) { (void)icon; (void)tonal; return D && time_next() ? "Next" : "Set"; }
static void time_edge_tap(void)
{
    if (!D) return;
    if (time_next()) { D->timeDone = true; fig_nav_push(&FIG_SCREEN_SET_DATE, FIG_ENTER_PUSH); return; }
    commit();
}
const fig_screen_t FIG_SCREEN_SET_TIME = { .name = "set time", .enter = time_enter, .step = time_step, .draw = time_draw,
                                           .draw_moving = time_moving, .moving_box = time_box, .press = time_press, .tap = time_tap,
                                           .drag = time_drag, .top_bar = time_bar, .edge_action = time_edge, .edge_tap = time_edge_tap };

// the date: day left, month right, the year as the capsule

static void date_label(int side, int k, char *out, int n, void *ctx)
{
    if (side == 0) snprintf(out, n, "%d", k + 1);
    else {                                          // upper case: no descenders (Sep, Aug) reaching into the box
        static const char *const UP[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
        snprintf(out, n, "%s", UP[k % 12]);
    }
}
static void date_changed(void *ctx)
{
    int dm = days_in(D->mon, D->year);
    if (D->day >= dm) D->day = dm - 1;              // 31 Feb turns back to the 28th (the wheel springs there)
}
static int year_count(void) { return NYEARS; }
static void year_item(int i, fig_menu_item_t *o)
{
    if (!D) return;
    snprintf(D->yearLabel[i], sizeof D->yearLabel[i], "%d", YEAR0 + i);
    o->label = D->yearLabel[i]; o->icon = -1; o->checked = D->year == YEAR0 + i;
}
static void year_pick(int i) { if (D) { D->year = YEAR0 + i; date_changed(NULL); } }
static const fig_menu_t YEARS = { .title = "Year", .count = year_count, .item = year_item, .pick = year_pick };
static const fig_top_bar_t *date_bar(void)
{
    if (!D) return NULL;
    snprintf(D->ylab, sizeof D->ylab, "%d", D->year);
    D->dbar = (fig_top_bar_t){ .n = 1, .slot = { { .kind = FIG_SLOT_BLIND, .icon = -1, .label = D->ylab, .a11y = "Year", .menu = &YEARS, .height = FIG_BLIND_FULL } } };
    return &D->dbar;
}
static void date_enter(void)
{
    if (!alloc()) return;
    if (!D->dateDone) {
        struct tm tm = picker_start();
        D->day = tm.tm_mday - 1; D->mon = tm.tm_mon; D->year = tm.tm_year + 1900;
        if (D->year < YEAR0) D->year = YEAR0;
        if (D->year >= YEAR0 + NYEARS) D->year = YEAR0 + NYEARS - 1;
    }
    D->dw = (fig_wheels_t){ .w = { { .n = 31, .cyclic = true, .value = &D->day }, { .n = 12, .cyclic = true, .value = &D->mon } },
                            .label = date_label, .changed = date_changed };
    wheels_fade(&D->dw);
    fig_wheels_init(&D->dw);
}
static void date_step(float dt) { if (D) fig_wheels_step(&D->dw, dt); }
static void date_draw(const fig_xf_t *f, float a) { (void)f; (void)a; }
static void date_moving(const fig_xf_t *f, float a) { if (D) fig_wheels_draw(f, a, &D->dw); }
static bool date_box(int b[4]) { return D && fig_wheels_moving_box(&D->dw, b); }
static void date_press(float x, float y, bool d) { if (D) fig_wheels_press(&D->dw, x, y, d); }
static void date_tap(float x, float y) { if (D) fig_wheels_tap(&D->dw, x, y); }
static bool date_drag(int p, int axis, float dx, float dy, float v) { return D && fig_wheels_drag(&D->dw, p, axis, dx, dy, v); }
static bool date_next(void) { return !fig__clock_known() && !D->timeDone; }
static const char *date_edge(int *icon, bool *tonal) { (void)icon; (void)tonal; return D && date_next() ? "Next" : "Set"; }
static void date_edge_tap(void)
{
    if (!D) return;
    if (date_next()) { D->dateDone = true; fig_nav_push(&FIG_SCREEN_SET_TIME, FIG_ENTER_PUSH); return; }
    commit();
}
const fig_screen_t FIG_SCREEN_SET_DATE = { .name = "set date", .enter = date_enter, .step = date_step, .draw = date_draw,
                                           .draw_moving = date_moving, .moving_box = date_box, .press = date_press, .tap = date_tap,
                                           .drag = date_drag, .top_bar = date_bar, .edge_action = date_edge, .edge_tap = date_edge_tap };

// ----- the time zone: its regions, then a region's zones (radio rows) -----

static int region_count(int r) { int n = 0; for (int i = 0; i < fig__zone_count(); i++) n += fig__zone_at(i)->region == r; return n; }
static void rg_fill(void)
{
    rows_t *R = &D->rg;
    int cur = fig__zone_current();
    const fig_zone_t *cz = fig__zone_at(cur);
    for (int r = 0; r < FIG_REGION_N; r++) {
        int i = r + 1;
        if (r == FIG_REGION_UTC) {
            bool on = cur == 0;
            snprintf(R->sub[i], sizeof R->sub[i], "No daylight saving");
            R->b[i].kind = on ? FIG_BTN_TONAL : FIG_BTN_CONTAINER;
            R->b[i].trailing = on ? FIG_TRAIL_RADIO_ON : FIG_TRAIL_RADIO_OFF;
        } else if (cz && cz->region == r) snprintf(R->sub[i], sizeof R->sub[i], "%s", cz->city);
        else snprintf(R->sub[i], sizeof R->sub[i], "%d zones", region_count(r));
    }
}
static void rg_enter(void)
{
    if (!alloc()) return;
    rows_t *R = &D->rg;
    memset(R, 0, sizeof *R);
    R->head = "Time zone";
    R->L.n = 1;
    for (int r = 0; r < FIG_REGION_N; r++) rows_add(R, K_BUTTON, fig__zone_region_name(r), "", -1);
    rg_fill();
    rows_layout(R, 1 + FIG_REGION_N);
    D->pickT = 0;
}
static void rg_step(float dt)
{
    if (!D) return;
    rg_fill();
    fig_list_step(&D->rg.L, dt);
    if (D->pickT > 0 && fig_now() - D->pickT > 0.25 && fig_nav_showing(&FIG_SCREEN_TZ_REGIONS)) { D->pickT = 0; fig__nav_back_to(&FIG_SCREEN_DATETIME); }
}
static void rg_draw(const fig_xf_t *f, float a) { if (D) fig_list_draw(&D->rg.L, f, a); }
static void rg_press(float x, float y, bool d) { if (D) fig_list_press(&D->rg.L, x, y, d); }
static void rg_tap(float x, float y)
{
    int i = D ? fig_list_hit(&D->rg.L, x, y) : -1;
    if (i < 1 || D->pickT > 0) return;
    fig_sfx(FIG_SFX_CLICK);
    int r = i - 1;
    if (r == FIG_REGION_UTC) { fig__zone_set(0); D->pickT = fig_now(); return; }      // its check shows, then back
    D->region = r;
    fig_nav_push(&FIG_SCREEN_TZ_ZONES, FIG_ENTER_PUSH);
}
static bool rg_drag(int p, int axis, float dx, float dy, float v) { return D && fig_list_drag(&D->rg.L, p, axis, dy); }
const fig_screen_t FIG_SCREEN_TZ_REGIONS = { .name = "time zone", .time = true, .enter = rg_enter, .step = rg_step, .draw = rg_draw,
                                             .press = rg_press, .tap = rg_tap, .drag = rg_drag };

static void zn_fill(void)
{
    rows_t *R = &D->zn;
    int cur = fig__zone_current();
    for (int i = 1; i < R->L.n; i++) {
        bool on = D->rowZone[i] == cur;
        R->b[i].kind = on ? FIG_BTN_TONAL : FIG_BTN_CONTAINER;
        R->b[i].trailing = on ? FIG_TRAIL_RADIO_ON : FIG_TRAIL_RADIO_OFF;
    }
}
static void zn_enter(void)
{
    if (!alloc()) return;
    rows_t *R = &D->zn;
    memset(R, 0, sizeof *R);
    R->head = fig__zone_region_name(D->region);
    R->L.n = 1;
    for (int z = 0; z < fig__zone_count() && R->L.n < MAXR; z++) {
        const fig_zone_t *Z = fig__zone_at(z);
        if (Z->region != D->region) continue;
        char o[48];
        fig__zone_offset(Z->posix, o, sizeof o);
        D->rowZone[rows_add(R, K_BUTTON, Z->city, o, -1)] = z;
    }
    zn_fill();
    rows_layout(R, R->L.n);
    D->pickT = 0;
}
static void zn_step(float dt)
{
    if (!D) return;
    zn_fill();
    fig_list_step(&D->zn.L, dt);
    if (D->pickT > 0 && fig_now() - D->pickT > 0.25) { D->pickT = 0; fig__nav_back_to(&FIG_SCREEN_DATETIME); }
}
static void zn_draw(const fig_xf_t *f, float a) { if (D) fig_list_draw(&D->zn.L, f, a); }
static void zn_press(float x, float y, bool d) { if (D) fig_list_press(&D->zn.L, x, y, d); }
static void zn_tap(float x, float y)
{
    int i = D ? fig_list_hit(&D->zn.L, x, y) : -1;
    if (i < 1 || D->pickT > 0) return;
    fig_sfx(FIG_SFX_CLICK);
    fig__zone_set(D->rowZone[i]);
    D->pickT = fig_now();                           // its check shows 250 ms, then back to Date & time
}
static bool zn_drag(int p, int axis, float dx, float dy, float v) { return D && fig_list_drag(&D->zn.L, p, axis, dy); }
const fig_screen_t FIG_SCREEN_TZ_ZONES = { .name = "time zones", .time = true, .enter = zn_enter, .step = zn_step, .draw = zn_draw,
                                           .press = zn_press, .tap = zn_tap, .drag = zn_drag };
