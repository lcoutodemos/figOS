// The watch faces (design/os/face-model.md): four faces after the Pixel Device 4
// defaults (Modular, the default; Bold; Companion, the face with an app's hero, offered only when an app has one; Card,
// after "Reveal"), typed complication data from registered providers, the renderers that fit any data into its slot,
// the digit roll on the minute, the wake motion, the ongoing-activity chip at 6 o'clock, the face picker (long press)
// and the slot editor with its provider list.
//
// Cost (design/os/performance.md): a face is drawn from state only, so the frame loop's probe skips every frame
// between minutes. What changes the frame: the minute (the digit roll: the time's box), a value (its slot), a running
// countdown's slot (once a second), the ongoing chip's turning ring (64 × 64 px a frame), the hero while it animates
// (its box), the picker and the editor while they move.
#include "sem.h"
#include "fig_os.h"
#include "face.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "fig_home.h"
#include "fig_notify.h"
#include "figos.h"
#include "fig_list.h"
#include "shapes.h"
#include "widgets.h"
#include "fig_dialog.h"
#include "fig_clock.h"

extern const fig_screen_t FIG_SCREEN_FACE;

#define C 233.0f
#define PI_F FIG_PI
static inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

// ===== the face colour (one per face: the date chip, arcs, icons, Bold's numerals; the rest near-white on black) =====
// Tones of the seed (material-color-utilities HCT, as faces.js applyColour): accent 80/40, bold 90/34, chip 24/14,
// onChip 92/14, track 24/8, disk 12/6, disk2 17/8, ink 96/6, dim 70/8 (tone/chroma); generated with the prototype's MCU.
enum { FC_ACCENT, FC_BOLD, FC_CHIP, FC_ONCHIP, FC_TRACK, FC_DISK, FC_DISK2, FC_INK, FC_DIM, FC_N };
static const struct { const char *name; uint32_t c[FC_N]; } PALS[] = {
    { "lavender", { 0xd0bcff, 0xe9ddff, 0x3c3747, 0xeee4fb, 0x3b3840, 0x211f24, 0x2b2931, 0xf8f2fa, 0xafa9b4 } },
    { "sky", { 0x90cdff, 0xcce5ff, 0x2e3b46, 0xdceaf9, 0x343a40, 0x1c2024, 0x252b30, 0xf1f4f9, 0xa6acb3 } },
    { "amber", { 0xf2be61, 0xffdea9, 0x443721, 0xfbe5c6, 0x40382c, 0x241f17, 0x30291e, 0xfdf2e5, 0xb6a999 } },
    { "coral", { 0xffb4a6, 0xffdad4, 0x4c332f, 0xffe2dd, 0x443633, 0x271d1c, 0x342724, 0xfff0ee, 0xbca7a3 } },
};
static fig_color_t FC[FC_N], ERR, TER;
static int palIdx = -1;

static void colours(void)
{
    if (palIdx < 0) {
        char b[16] = "";
        palIdx = 0;
        if (settings_get("fc.col", b, sizeof b))
            for (int i = 0; i < (int)(sizeof PALS / sizeof PALS[0]); i++) if (!strcmp(b, PALS[i].name)) palIdx = i;
        for (int i = 0; i < FC_N; i++) FC[i] = fig_hex(PALS[palIdx].c[i]);
        const fig_theme_t *th = fig_theme_for_seed(0x8858F8);
        ERR = th->error; TER = th->tertiary;
    }
}

// ===== providers: the apps' (fig_app_t.complications), the system's, and the old calls' (shims) =====

typedef struct { const fig_comp_provider_t *p; const fig_app_t *app; } reg_t;
#define MAXPROV 32
static reg_t *reg;                 // [MAXPROV], PSRAM
static int nreg = -1, regApps = -1;
static uint32_t regVer;                // bumps when the registry is rebuilt (assignments are resolved again)

// sys.battery: the battery as short text ("82%") or a ranged value; the bolt while charging; error at ≤ 15 %
extern const fig_screen_t FIG_SCREEN_BATTERY;
static bool battery_get(fig_comp_type_t type, fig_comp_data_t *d)
{
    bool usb = false, charging = false;
    int b = board_battery(&usb, &charging);
    if (!(board_caps() & BOARD_CAP_BATTERY)) { d->type = FIG_COMP_EMPTY; return true; }   // no battery: the slot goes
    if (b < 0) return false;
    if (b > 100) b = 100;
    snprintf(d->text, sizeof d->text, "%d%%", b);
    d->icon = charging ? FIG_ICON_BOLT : FIG_ICON_BATTERY;
    d->value = (float)b; d->min = 0; d->max = 100;
    d->tint = b <= 15 && !charging ? FIG_TINT_ERROR : FIG_TINT_NORMAL;
    snprintf(d->desc, sizeof d->desc, "Battery %d%%%s", b, charging ? ", charging" : "");
    (void)type;
    return true;
}
static void battery_tap(void) { fig_nav_push(&FIG_SCREEN_BATTERY, FIG_ENTER_PUSH); }
static const fig_comp_provider_t SYS_BATTERY = { .id = "sys.battery", .name = "Battery",
    .types = FIG_COMP_T(FIG_COMP_SHORT_TEXT) | FIG_COMP_T(FIG_COMP_RANGED_VALUE), .get = battery_get, .on_tap = battery_tap };

// app shortcuts (API 1.6, Wear's "App shortcut"): for each app with artwork (fig_app_t.icon_image), "<app>.app", a
// SMALL_IMAGE of its icon; a tap opens it (the provider has no on_tap: the app's on_open, grown out of the slot)
#define NSHORT 8
static struct short_s { const fig_app_t *app; char id[32]; fig_comp_provider_t p; } *shorts;   // [NSHORT], PSRAM
static int nshort;
static void short_draw(const fig_xf_t *f, float a, float cx, float cy, float d, const void *ctx)
{
    const fig_app_t *app; memcpy(&app, ctx, sizeof app);
    fig_app_icon(f, a, app, cx, cy, d);
}
static bool short_fill(int i, fig_comp_data_t *d)
{
    d->type = FIG_COMP_SMALL_IMAGE; d->draw_image = short_draw;
    memcpy(d->image_ctx, &shorts[i].app, sizeof shorts[i].app);
    snprintf(d->desc, sizeof d->desc, "%s", shorts[i].app->name);
    return true;
}
#define SHORT_GET(n) static bool short_get##n(fig_comp_type_t t, fig_comp_data_t *d) { (void)t; return short_fill(n, d); }
SHORT_GET(0) SHORT_GET(1) SHORT_GET(2) SHORT_GET(3) SHORT_GET(4) SHORT_GET(5) SHORT_GET(6) SHORT_GET(7)
static bool (*const SHORT_GETS[NSHORT])(fig_comp_type_t, fig_comp_data_t *) = { short_get0, short_get1, short_get2, short_get3,
                                                                                 short_get4, short_get5, short_get6, short_get7 };
static void shorts_build(void)
{
    if (!shorts) shorts = heap_caps_calloc(NSHORT, sizeof *shorts, MALLOC_CAP_SPIRAM);
    nshort = 0;
    for (int i = 0; shorts && i < fig_app_count() && nshort < NSHORT; i++) {
        const fig_app_t *a = fig_app_at(i);
        if (!a->icon_image) continue;
        struct short_s *e = &shorts[nshort];
        e->app = a;
        snprintf(e->id, sizeof e->id, "%s.app", a->id);
        e->p = (fig_comp_provider_t){ .id = e->id, .name = a->name,
                                      .types = FIG_COMP_T(FIG_COMP_SMALL_IMAGE), .get = SHORT_GETS[nshort] };
        nshort++;
    }
}

static void reg_build(void)
{
    if (!reg) reg = heap_caps_calloc(MAXPROV, sizeof *reg, MALLOC_CAP_SPIRAM);
    if (!reg) { nreg = 0; return; }
    if (nreg >= 0 && regApps == fig_app_count()) return;
    nreg = 0;
    reg[nreg++] = (reg_t){ &SYS_BATTERY, NULL };
    for (int i = 0; i < fig_app_count(); i++) {
        const fig_app_t *a = fig_app_at(i);
        for (int k = 0; a->complications && a->complications[k] && nreg < MAXPROV; k++) reg[nreg++] = (reg_t){ a->complications[k], a };
    }
    shorts_build();
    for (int i = 0; i < nshort && nreg < MAXPROV; i++) reg[nreg++] = (reg_t){ &shorts[i].p, shorts[i].app };
    {
        int want = 1 + nshort;
        for (int i = 0; i < fig_app_count(); i++) for (int k = 0; fig_app_at(i)->complications && fig_app_at(i)->complications[k]; k++) want++;
        static bool told;
        if (want > MAXPROV && !told) { told = true; ESP_LOGW("figos", "%d complication providers, %d kept (MAXPROV)", want, MAXPROV); }
    }
    regApps = fig_app_count();
    regVer++;
}
static int reg_find(const char *id)
{
    reg_build();
    for (int i = 0; id && i < nreg; i++) if (!strcmp(reg[i].p->id, id)) return i;
    return -1;
}

// heroes: apps with one (the old call's too)
static const fig_face_hero_t *hero_of(const fig_app_t *a) { return a ? a->hero : NULL; }
static const fig_app_t *hero_app(const char *id)
{
    for (int i = 0; i < fig_app_count(); i++) { const fig_app_t *a = fig_app_at(i); if (hero_of(a) && (!id || !strcmp(a->id, id))) return a; }
    return NULL;
}

// ===== the faces: their layout (face-model.md §2; faces.js FACES) =====

enum { SH_CIRCLE, SH_INLINE, SH_CHIP };
typedef struct {
    const char *id, *label;
    uint8_t shape;
    float x, y, d;                 // centre; diameter (circle) or the widest it may be (inline, chip)
    uint8_t order[3];              // the types it shows, in order (the first the provider also gives wins)
    const char *def[3];            // default providers, the first one there wins (Wear's default policy)
} slot_t;
typedef struct {
    const char *code, *name;
    int n;
    slot_t s[3];
    bool hero;                     // its hero box: (135, 214) 196 × 146, the caption under it at y 362
} face_t;
enum { F_MODULAR, F_BOLD, F_COMPANION, F_CARD, NFACES };
#define RV FIG_COMP_RANGED_VALUE
#define ST FIG_COMP_SHORT_TEXT
#define SI FIG_COMP_SMALL_IMAGE
static const face_t FACES[NFACES] = {
    { "md", "Modular", 3, {
        { "l", "Left", SH_CIRCLE, 118, 306, 92, { RV, ST, SI }, { "sys.battery" } },
        { "b", "Middle", SH_CIRCLE, 233, 306, 92, { ST, SI, RV }, { "stopwatch.time" } },
        { "r", "Right", SH_CIRCLE, 348, 306, 92, { RV, ST, SI }, { "timer.left", "stopwatch.time" } } } },
    { "bd", "Bold", 1, { { "m", "Middle", SH_INLINE, 0, 227, 150, { ST, RV, SI }, { "sys.battery" } } } },
    { "co", "Companion", 2, {
        { "l", "Left", SH_CIRCLE, 76, 300, 88, { RV, ST, SI }, { "sys.battery" } },
        { "r", "Right", SH_CIRCLE, 390, 300, 88, { RV, ST, SI }, { "timer.left", "stopwatch.time" } } }, true },
    { "cd", "Card", 3, {
        { "c", "In the card", SH_CHIP, 233, 262, 200, { ST, RV, SI }, { "sys.battery" } },
        { "l", "Left", SH_CIRCLE, 140, 362, 84, { ST, SI, RV }, { "stopwatch.time" } },
        { "r", "Right", SH_CIRCLE, 326, 362, 84, { RV, ST, SI }, { "timer.left", "stopwatch.time" } } } },
};
#define HERO_X 135.0f
#define HERO_Y 214.0f
#define HERO_W 196.0f
#define HERO_H 146.0f
#define HERO_CAP_Y 362.0f

static int curFace = -1;           // the face shown (setting "face")

static int face_from_setting(void)
{
    char b[8] = "";
    if (settings_get("face", b, sizeof b))
        for (int i = 0; i < NFACES; i++) if (!strcmp(b, FACES[i].code)) return i;
    return F_MODULAR;
}
/// The faces the picker offers, in order: Companion only when an app has a hero; then the apps that can be the face
/// (NFACES + their index).
#define MAXOFFER (NFACES + 12)
static int offered(int *out)
{
    int n = 0;
    for (int i = 0; i < NFACES; i++) if (!FACES[i].hero || hero_app(NULL)) out[n++] = i;
    for (int i = 0; i < fig_app_count() && n < MAXOFFER; i++) if (fig_app_at(i)->face_screen) out[n++] = NFACES + i;
    return n;
}
static const char *entry_name(int e) { return e < NFACES ? FACES[e].name : fig_app_at(e - NFACES)->name; }

// ===== slots: who fills each (settings fc.<face>.<slot>; "none": Nothing), and their data =====

typedef struct {
    int prov;                      // reg index, −1: empty
    fig_comp_data_t d;             // the last data (as the provider gave it)
    bool have, expiredAsked;       // (asked again once at its expiry)
    fig_spring_t arc, pop;             // a ranged value springs from its old value; a count pops
} slotc_t;
static slotc_t *SC;                // [NFACES][3], PSRAM
static uint32_t asgVer = (uint32_t)-1;
static char heroId[NFACES][32];
static bool dirtyAll = true;
static char dirtyId[4][32];
static uint32_t heroVer;           // bumps on fig_comp_changed("<app>.hero"): a still hero is drawn again
static int ndirty;

// A product built with figOS may name its own default provider for a slot (the face's code, the slot's id), tried
// before the OS's defaults; this weak definition names none, and a product's own definition replaces it.
__attribute__((weak)) const char *fig__face_product_default(const char *face, const char *slot)
{
    (void)face; (void)slot;
    return NULL;
}

static void slot_key(char *k, size_t n, int fi, const char *slot) { snprintf(k, n, "fc.%s.%s", FACES[fi].code, slot); }

static void resolve(void)
{
    reg_build();
    if (asgVer == regVer) return;
    asgVer = regVer;
    for (int fi = 0; fi < NFACES; fi++) {
        for (int si = 0; si < FACES[fi].n; si++) {
            const slot_t *s = &FACES[fi].s[si];
            char k[16], v[32] = "";
            slot_key(k, sizeof k, fi, s->id);
            int p = -1;
            if (settings_get(k, v, sizeof v)) p = strcmp(v, "none") ? reg_find(v) : -1;   // an app that went: empty
            else {
                const char *pd = fig__face_product_default(FACES[fi].code, s->id);
                if (pd) p = reg_find(pd);
                for (int j = 0; j < 3 && s->def[j] && p < 0; j++) p = reg_find(s->def[j]);
            }
            SC[fi * 3 + si].prov = p;
        }
        if (FACES[fi].hero) {
            char k[16], v[32] = "";
            slot_key(k, sizeof k, fi, "hero");
            const fig_app_t *a = settings_get(k, v, sizeof v) ? (strcmp(v, "none") ? hero_app(v) : NULL) : hero_app(NULL);
            snprintf(heroId[fi], sizeof heroId[fi], "%s", a ? a->id : "");
        }
    }
    dirtyAll = true;
}

static bool provides(const fig_comp_provider_t *p, int t) { return p && (p->types & FIG_COMP_T(t)); }

/// What a slot shows now from its provider (Wear's rule: the slot's first type the provider also gives).
static void query(int fi, int si)
{
    slotc_t *c = &SC[fi * 3 + si];
    const slot_t *s = &FACES[fi].s[si];
    fig_comp_data_t d;
    memset(&d, 0, sizeof d);
    d.icon = -1;
    if (c->prov < 0) d.type = FIG_COMP_EMPTY;
    else {
        const fig_comp_provider_t *p = reg[c->prov].p;
        int type = -1;
        for (int j = 0; j < 3 && s->order[j]; j++) if (provides(p, s->order[j])) { type = s->order[j]; break; }
        if (type < 0) d.type = FIG_COMP_EMPTY;
        else {
            d.type = (fig_comp_type_t)type;
            bool ok = p->get && p->get((fig_comp_type_t)type, &d);
            if (!ok) d.type = FIG_COMP_NO_DATA;
            else if (d.type != type && d.type != FIG_COMP_EMPTY && d.type != FIG_COMP_NO_DATA) d.type = (fig_comp_type_t)type;
            d.text[sizeof d.text - 1] = d.title[sizeof d.title - 1] = d.long_text[sizeof d.long_text - 1] = d.desc[sizeof d.desc - 1] = 0;
        }
    }
    // motion on a change: a ranged value springs from where it was; a count with an image pops
    if (c->have && c->d.type == d.type && fi == curFace) {
        if (d.type == FIG_COMP_RANGED_VALUE && d.count_to == 0 && d.count_from == 0 && d.value != c->d.value) {
            float r0 = clamp01((c->d.value - c->d.min) / fmaxf(1e-6f, c->d.max - c->d.min));
            fig_spring_init(&c->arc, r0, FIG_SPRING_WEAR_EXPRESSIVE_DEFAULT_SPATIAL, 0.001f);
            fig_spring_to(&c->arc, clamp01((d.value - d.min) / fmaxf(1e-6f, d.max - d.min)));
        }
        if (d.type == FIG_COMP_SHORT_TEXT && d.draw_image && strcmp(d.text, c->d.text)) {
            fig_spring_init(&c->pop, 1.25f, FIG_SPRING_WEAR_EXPRESSIVE_FAST_SPATIAL, 0.001f);
            fig_spring_to(&c->pop, 1);
        }
    }
    if (d.valid_until != c->d.valid_until) c->expiredAsked = false;
    c->d = d; c->have = true;
}

void fig_comp_changed(const char *id)
{
    if (!id) { dirtyAll = true; heroVer++; return; }
    size_t l = strlen(id);
    if (l > 5 && !strcmp(id + l - 5, ".hero")) { heroVer++; return; }   // a hero's still look changed
    for (int i = 0; i < ndirty; i++) if (!strcmp(dirtyId[i], id)) return;
    if (ndirty < 4) snprintf(dirtyId[ndirty++], sizeof dirtyId[0], "%s", id);
    else dirtyAll = true;
}

static void refresh(bool all)
{
    if (!SC) return;
    resolve();
    for (int fi = 0; fi < NFACES; fi++)
        for (int si = 0; si < FACES[fi].n; si++) {
            slotc_t *c = &SC[fi * 3 + si];
            bool want = all || dirtyAll || !c->have;
            for (int k = 0; !want && k < ndirty && c->prov >= 0; k++) want = !strcmp(reg[c->prov].p->id, dirtyId[k]);
            if (want) query(fi, si);
        }
    dirtyAll = false; ndirty = 0;
}

/// m:ss under an hour, 1h15 from an hour (faces.js fmtShortTime).
static void fmt_short(char *b, size_t n, int s)
{
    char t[32];
    if (s < 0) s = 0;
    if (s > 359999) s = 359999;                                  // 99h59 at most: it always fits
    if (s >= 3600) snprintf(t, sizeof t, "%dh%02d", s / 3600, s % 3600 / 60);
    else snprintf(t, sizeof t, "%d:%02d", s / 60, s % 60);
    size_t l = strnlen(t, n - 1);
    memcpy(b, t, l); b[l] = 0;
}
void fig_comp_time(char *text12, int seconds) { fmt_short(text12, 12, seconds); }

/// The data as it stands now: expired → NO_DATA (the icon or image stays, as the placeholder); a countdown's or
/// count-up's text and value from the clock, in whole seconds (so it changes once a second).
static void effective(const fig_comp_data_t *d, fig_comp_data_t *e)
{
    *e = *d;
    double now = fig_now();
    if (e->type != FIG_COMP_EMPTY && ((d->valid_until > 0 && now >= d->valid_until) || (d->valid_from > 0 && now < d->valid_from)))
        e->type = FIG_COMP_NO_DATA;
    if (e->type != FIG_COMP_SHORT_TEXT && e->type != FIG_COMP_RANGED_VALUE) return;
    int secs = -1;
    if (d->count_to != 0) { double r = d->count_to - now; secs = r > 0 ? (int)ceil(r) : 0; }
    else if (d->count_from != 0) { double r = now - d->count_from; secs = r > 0 ? (int)r : 0; }
    if (secs < 0) return;
    if (!d->text[0]) fmt_short(e->text, sizeof e->text, secs);
    if (e->type == FIG_COMP_RANGED_VALUE) e->value = (float)secs;
}

// ===== ongoing activities (the OS's, on every face at 6 o'clock) =====
// A handle is the slot and its generation (slot | seq << 4): a handle whose activity ended or timed out (and whose slot
// another app took since) does nothing.

#define NONGOING 4
typedef struct {
    bool on;
    const fig_app_t *app;
    fig_ongoing_t o;
    char status[48], same[32];
    double started, updated;
    uint32_t seq;
} og_t;
static og_t *ogp;                  // [NONGOING], PSRAM
#define og ogp
static bool og_ready(void) { if (!ogp) ogp = heap_caps_calloc(NONGOING, sizeof *ogp, MALLOC_CAP_SPIRAM); return ogp != NULL; }
static uint32_t ogSeq;
static fig_spring_t ogScale;
static const fig_app_t *ogShown;   // the app whose chip shows (the chip scales in and out between them)
static og_t ogSnap;                // what the chip showed last (drawn while it scales out after its activity ended)
static bool ogSnapOn;

static int og_slot(int h)
{
    if (!ogp || h < 0) return -1;
    int i = h & 15;
    return i < NONGOING && og[i].on && og[i].seq == (uint32_t)h >> 4 ? i : -1;
}
static float quant(float p) { return p < 0 ? -1 : roundf(fminf(p, 1) * 360) / 360; }   // ½° steps: no new frame each frame

int fig_ongoing_start(const fig_app_t *app, const fig_ongoing_t *o)
{
    if (!app || !o || !og_ready()) return -1;
    int h = -1;
    for (int i = 0; i < NONGOING; i++) if (!og[i].on) { h = i; break; }
    if (h < 0) return -1;
    og_t *e = &og[h];
    memset(e, 0, sizeof *e);
    e->o = *o;
    e->on = true; e->app = app;
    e->o.progress = quant(e->o.progress);
    snprintf(e->status, sizeof e->status, "%s", o->status ? o->status : "");
    snprintf(e->same, sizeof e->same, "%s", o->same_as ? o->same_as : "");
    e->o.status = e->status; e->o.same_as = e->same[0] ? e->same : NULL;
    e->started = e->updated = fig_now();
    e->seq = ++ogSeq & 0x0FFFFFFF;
    return (int)(h | e->seq << 4);
}
void fig_ongoing_update(int h, float progress, const char *status)
{
    int i = og_slot(h);
    if (i < 0) return;
    og[i].o.progress = quant(progress);
    if (status) snprintf(og[i].status, sizeof og[i].status, "%s", status);
    og[i].updated = fig_now();
}
void fig_ongoing_end(int h) { int i = og_slot(h); if (i >= 0) og[i].on = false; }
float fig_ongoing_progress(const fig_app_t *app, bool *has)
{
    int best = -1;
    for (int i = 0; ogp && i < NONGOING; i++) if (og[i].on && og[i].app == app && (best < 0 || og[i].seq > og[best].seq)) best = i;
    if (has) *has = best >= 0;
    return best >= 0 ? og[best].o.progress : -1;
}

/// Whether a face shows the activity already (a slot with its provider's data, any of the app's when it names none;
/// or the app's hero): it isn't repeated there.
static bool face_shows(int fi, const og_t *e)
{
    for (int si = 0; si < FACES[fi].n; si++) {
        const slotc_t *c = &SC[fi * 3 + si];
        if (c->prov < 0 || c->d.type == FIG_COMP_EMPTY) continue;
        if (e->same[0] ? !strcmp(reg[c->prov].p->id, e->same) : reg[c->prov].app == e->app) return true;
    }
    return FACES[fi].hero && heroId[fi][0] && e->app && !strcmp(heroId[fi], e->app->id);
}
/// The activity a face shows: the most recent one it doesn't show already (−1: none). (A pure read: timeouts are
/// fig__face_step's.)
static int ongoing_for(int fi)
{
    int best = -1;
    if (!ogp) return -1;
    for (int i = 0; i < NONGOING; i++) {
        if (!og[i].on || face_shows(fi, &og[i])) continue;
        if (best < 0 || og[i].seq > og[best].seq) best = i;
    }
    return best;
}
static void ongoing_timeouts(void)
{
    double now = fig_now();
    for (int i = 0; ogp && i < NONGOING; i++)
        if (og[i].on && now - og[i].updated > (og[i].o.timeout_s ? og[i].o.timeout_s : 600)) og[i].on = false;
}

// ===== motion state =====

typedef struct { char cur[8], old[8]; fig_spring_t p; bool rolling; } roll_t;
static struct {
    bool inited;
    roll_t roll[2];                // the time (Bold: the hour), Bold's minutes
    int lastMin;
    double secT;                   // the slots are asked again every second
    // wake: the time from 0.94, the slots from 0.8 one after another (fading), the hero from 0.9
    bool waking;
    float wakeT;
    fig_spring_t wk[5];
    bool wkOn[5];
    // the picker and the editor
    int mode;                      // 0 the face, 1 the picker, 2 the editor
    fig_spring_t zoom;                 // 1: the face; 0: the picker (faces at 0.6)
    fig_spring_t pos;                  // the picker's page (an index in the offered faces)
    fig_spring_t editK;                // 0 → 1: the editor (the face at 0.86)
    float dragP0;
    bool dragging;
    int pressedSlot;
    // long press on the face
    bool down, lpFired;
    double downT;
    float downX, downY;
    int listFace, listSlot;        // the provider list's slot (−1: the hero)
} *Mp;                             // PSRAM (internal RAM is the network's)
#define M (*Mp)

static bool slot_filled(int fi, int si)
{
    fig_comp_data_t D;
    effective(&SC[fi * 3 + si].d, &D);
    return D.type != FIG_COMP_EMPTY;
}

/// Where a circle slot sits now. Circles in one row (the same y, on a face without a hero) are laid out symmetrically
/// by how many are filled: one in the middle, two either side of it, three left, middle and right, at the row's pitch.
/// The editor (and an empty slot) keeps the full row's places.
static float slot_x(int fi, int si)
{
    const face_t *F = &FACES[fi];
    const slot_t *s = &F->s[si];
    if (s->shape != SH_CIRCLE || F->hero || M.editK.value > 0.01f || !slot_filled(fi, si)) return s->x;
    float lo = 1e9f, hi = -1e9f;
    int n = 0, k = 0, rank = 0;
    for (int j = 0; j < F->n; j++) {
        const slot_t *t = &F->s[j];
        if (t->shape != SH_CIRCLE || t->y != s->y) continue;
        n++; lo = fminf(lo, t->x); hi = fmaxf(hi, t->x);
        if (slot_filled(fi, j)) { if (t->x < s->x) rank++; k++; }
    }
    if (n < 2 || k < 1) return s->x;
    float pitch = (hi - lo) / (n - 1);
    return C + pitch * (rank - (k - 1) / 2.0f);
}

static void init(void)
{
    if (Mp) return;
    Mp = heap_caps_calloc(1, sizeof *Mp, MALLOC_CAP_SPIRAM);
    if (!Mp) return;
    M.inited = true;
    SC = heap_caps_calloc(NFACES * 3, sizeof(slotc_t), MALLOC_CAP_SPIRAM);
    for (int i = 0; SC && i < NFACES * 3; i++) {
        fig_spring_init(&SC[i].arc, 0, FIG_SPRING_WEAR_EXPRESSIVE_DEFAULT_SPATIAL, 0.001f);
        fig_spring_init(&SC[i].pop, 1, FIG_SPRING_WEAR_EXPRESSIVE_FAST_SPATIAL, 0.001f);
        SC[i].prov = -1;
    }
    curFace = face_from_setting();
    fig_spring_init(&M.zoom, 1, FIG_SPRING_WEAR_STANDARD_DEFAULT_SPATIAL, 0.0005f);
    fig_spring_init(&M.pos, 0, (fig_spring_spec_t){ 400, 1 }, 0.0005f);
    fig_spring_init(&M.editK, 0, FIG_SPRING_WEAR_STANDARD_DEFAULT_SPATIAL, 0.0005f);
    fig_spring_init(&ogScale, 0, FIG_SPRING_WEAR_EXPRESSIVE_DEFAULT_SPATIAL, 0.001f);
    for (int i = 0; i < 2; i++) fig_spring_init(&M.roll[i].p, 1, FIG_SPRING_WEAR_SLOW_EFFECTS, 0.002f);
    M.lastMin = -1; M.pressedSlot = -1;
    colours();
    refresh(true);
}

// ===== drawing helpers =====

/// A text layer fitted into max_w: the first size of sizes (px, largest first) that fits, else the last one ellipsized.
static const fig_text_layer_t *fit_layer(const fig_text_style_t *base, const float *sizes, int n, const char *s, float max_w, fig_text_style_t *used)
{
    for (int i = 0; i < n; i++) {
        fig_text_style_t st = fig_text_scaled(base, sizes[i] / base->size);
        if (fig_text_width(&st, s) <= max_w || i == n - 1) {
            if (used) *used = st;
            if (fig_text_width(&st, s) <= max_w) return fig_text_layer(&st, s, 0, 1, FIG_TEXT_LEFT);
            return fig_text_layer(&st, s, max_w, 1, FIG_TEXT_CENTER);   // the smallest still too wide: ellipsized
        }
    }
    return NULL;
}
/// Where a style's digits sit in its line box (ink top and height of "0"), to centre numbers on a point.
static void digit_box(const fig_text_style_t *st, float *top, float *h)
{
    const fig_text_layer_t *z = fig_text_layer(st, "0", 0, 1, FIG_TEXT_LEFT);
    *top = z ? z->oy : st->size * 0.2f; *h = z ? z->h : st->size * 0.7f;
}
/// A layer centred on (cx, cy): horizontally by its box, vertically by its style's digits.
static void layer_c(const fig_xf_t *f, float a, const fig_text_layer_t *l, const fig_text_style_t *st, float cx, float cy, fig_color_t c)
{
    if (!l) return;
    float dt, dh;
    digit_box(st, &dt, &dh);
    fig_layer(l, f, cx - l->box_w / 2, cy - dt - dh / 2, c, a);
}
/// A dashed ring (the editor's slot outlines).
static void dashed_ring(const fig_xf_t *f, float a, float cx, float cy, float r, fig_color_t c)
{
    const int n = 28;
    for (int i = 0; i < n; i++) {
        float a0 = i * 2 * PI_F / n, a1 = a0 + PI_F / n;
        fig_gfx_arc(FIG_X(f, cx), FIG_Y(f, cy), r * f->k, 3 * f->k, a0, a1, c, a);
    }
}
/// A dashed rounded rectangle (dash 10, gap 8).
static void dashed_rrect(const fig_xf_t *f, float a, float x, float y, float w, float h, float r, fig_color_t c)
{
    if (r > h / 2) r = h / 2;
    if (r > w / 2) r = w / 2;
    float sl = w - 2 * r, sv = h - 2 * r, arc = PI_F / 2 * r, per = 2 * sl + 2 * sv + 4 * arc;
    int n = (int)(per / 18);
    if (n < 4) n = 4;
    float step = per / n;
    for (int i = 0; i < n; i++) {
        float pts[8];
        for (int e = 0; e < 2; e++) {
            float u = fmodf(i * step + e * step * 0.55f, per), px, py;
            if (u < sl) { px = x + r + u; py = y; }
            else if ((u -= sl) < arc) { float t = u / r - PI_F / 2; px = x + w - r + r * cosf(t); py = y + r + r * sinf(t); }
            else if ((u -= arc) < sv) { px = x + w; py = y + r + u; }
            else if ((u -= sv) < arc) { float t = u / r; px = x + w - r + r * cosf(t); py = y + h - r + r * sinf(t); }
            else if ((u -= arc) < sl) { px = x + w - r - u; py = y + h; }
            else if ((u -= sl) < arc) { float t = u / r + PI_F / 2; px = x + r + r * cosf(t); py = y + h - r + r * sinf(t); }
            else if ((u -= arc) < sv) { px = x; py = y + h - r - u; }
            else { u -= sv; float t = u / r + PI_F; px = x + r + r * cosf(t); py = y + r + r * sinf(t); }
            pts[e * 2] = FIG_X(f, px); pts[e * 2 + 1] = FIG_Y(f, py);
        }
        fig_gfx_line(pts[0], pts[1], pts[2], pts[3], 3 * f->k, c, a);
    }
}

static fig_color_t ink_of(const fig_comp_data_t *d) { return d->tint == FIG_TINT_QUIET ? FC[FC_DIM] : d->tint == FIG_TINT_ERROR ? ERR : FC[FC_INK]; }
static fig_color_t accent_of(const fig_comp_data_t *d) { return d->tint == FIG_TINT_ERROR ? ERR : FC[FC_ACCENT]; }

// ===== the renderers (face-model.md §3): content always inside its slot =====

static const float SZ_RANGED[] = { 30, 28, 26, 24, 22, 20, 18, 16 };
static const float SZ_SHORT_ICON[] = { 28, 26, 24, 22, 20 };
static const float SZ_SHORT[] = { 30, 28, 26, 24, 22, 20 };
static const float SZ_SHORT_TITLED[] = { 30, 28, 26, 24 };
static const float SZ_TITLE[] = { 20, 18 };
#define NSZ(a) ((int)(sizeof a / sizeof a[0]))

static void render_circle(const fig_xf_t *f0, float a, float cx, float cy, float d, const fig_comp_data_t *D, slotc_t *anim)
{
    float c = d / 2, inner = d - 30;
    fig_xf_t g = *f0;
    if (anim && fig_spring_moving(&anim->pop)) {                     // a count pops (about the slot's middle)
        float k = anim->pop.value;
        g = fig_xf_in(f0, (fig_xf_t){ k, (cx - C) * (1 - k), (cy - C) * (1 - k) });
    }
    const fig_xf_t *f = &g;
    fig_text_style_t st;
    switch (D->type) {
    case FIG_COMP_EMPTY: return;
    case FIG_COMP_RANGED_VALUE: {
        float r = c - 6, sw = 8, a0 = PI_F / 2 + PI_F / 6, a1 = a0 + PI_F * 5 / 3;
        float fr = clamp01((D->value - D->min) / fmaxf(1e-6f, D->max - D->min));
        if (anim && fig_spring_moving(&anim->arc)) fr = clamp01(anim->arc.value);
        fig_color_t col = accent_of(D);
        fig_gfx_arc(FIG_X(f, cx), FIG_Y(f, cy), r * f->k, sw * f->k, a0, a1, FC[FC_TRACK], a);
        if (fr > 0.004f) fig_gfx_arc(FIG_X(f, cx), FIG_Y(f, cy), r * f->k, sw * f->k, a0, a0 + (a1 - a0) * fr, col, a);
        else fig_circle(f, cx + r * cosf(a0), cy + r * sinf(a0), sw / 2, col, a);
        const fig_text_layer_t *l = fit_layer(&FIG_TYPE_NUMERAL_SMALL, SZ_RANGED, NSZ(SZ_RANGED), D->text, inner - 2, &st);
        layer_c(f, a, l, &st, cx, cy - 2, FC[FC_INK]);
        if (D->icon > 0) fig_icon(f, D->icon, cx, cy + c - 18, 24, col, a);
        return;
    }
    default: break;
    }
    fig_circle(f, cx, cy, c, FC[FC_DISK], a);
    if (D->type == FIG_COMP_NO_DATA) {
        bool ph = D->icon > 0 || D->draw_image;
        if (D->draw_image) D->draw_image(f, a * 0.5f, cx, cy - c + 36 - 15, 30, D->image_ctx);
        else if (D->icon > 0) fig_icon(f, D->icon, cx, cy - 21, 30, FC[FC_DIM], a * 0.5f);
        static const float S30[] = { 30 };
        const fig_text_layer_t *l = fit_layer(&FIG_TYPE_NUMERAL_SMALL, S30, 1, "--", inner, &st);
        layer_c(f, a, l, &st, cx, ph ? cy + 15 : cy, FC[FC_DIM]);
        return;
    }
    if (D->type == FIG_COMP_SMALL_IMAGE) {
        if (D->draw_image) D->draw_image(f, a, cx, cy, d, D->image_ctx);
        else if (D->icon > 0) fig_icon(f, D->icon, cx, cy, d * 0.5f, FC[FC_ACCENT], a);
        return;
    }
    // SHORT_TEXT (or LONG_TEXT's text, shortened: a circle has no room for a line)
    const char *txt = D->type == FIG_COMP_LONG_TEXT ? D->long_text : D->text;
    fig_color_t ink = ink_of(D);
    bool img = D->draw_image != NULL, ic = D->icon > 0;
    if ((img || ic) && !D->title[0]) {
        float isz = img ? roundf(d * 0.4f) : 30;
        float icy = cy - 4 - isz / 2;
        if (img) D->draw_image(f, a, cx, icy, isz, D->image_ctx);
        else fig_icon(f, D->icon, cx, icy, isz, accent_of(D), a);
        const fig_text_layer_t *l = fit_layer(&FIG_TYPE_NUMERAL_SMALL, SZ_SHORT_ICON, NSZ(SZ_SHORT_ICON), txt, inner + 6, &st);
        layer_c(f, a, l, &st, cx, cy + 15, ink);
    } else if ((img || ic) && D->title[0]) {
        if (img) D->draw_image(f, a, cx, cy - 26, 28, D->image_ctx);
        else fig_icon(f, D->icon, cx, cy - 26, 28, FC[FC_ACCENT], a);
        const fig_text_layer_t *l = fit_layer(&FIG_TYPE_NUMERAL_SMALL, SZ_SHORT_TITLED, NSZ(SZ_SHORT_TITLED), txt, inner, &st);
        layer_c(f, a, l, &st, cx, cy + 4, ink);
        l = fit_layer(&FIG_TYPE_TITLE_SMALL, SZ_TITLE, NSZ(SZ_TITLE), D->title, inner, &st);
        layer_c(f, a, l, &st, cx, cy + 27, FC[FC_DIM]);
    } else {
        const fig_text_layer_t *l = fit_layer(&FIG_TYPE_NUMERAL_SMALL, SZ_SHORT, NSZ(SZ_SHORT), txt, inner, &st);
        layer_c(f, a, l, &st, cx, cy, ink);
    }
}

/// Wear's short text with no container: the icon (or image) and one line; returns its width (draw false: measure only).
static float render_inline(const fig_xf_t *f, float a, float x, float cy, float max_w, const fig_comp_data_t *D, float size, bool draw)
{
    if (D->type == FIG_COMP_EMPTY) return 0;
    bool nd = D->type == FIG_COMP_NO_DATA, err = D->tint == FIG_TINT_ERROR;
    bool img = D->draw_image != NULL, ic = D->icon > 0;
    float iw = (img || ic) ? size + 4 : 0, gap = iw ? 6 : 0;
    char txt[64];
    if (nd) snprintf(txt, sizeof txt, "--");
    else if (D->type == FIG_COMP_LONG_TEXT) snprintf(txt, sizeof txt, "%s", D->long_text);
    else if (D->type == FIG_COMP_SMALL_IMAGE) txt[0] = 0;
    else snprintf(txt, sizeof txt, "%s%s%s", D->text, D->title[0] ? " " : "", D->title);
    const float sizes[4] = { size, size - 2, size - 4, size - 6 };
    fig_text_style_t st;
    const fig_text_layer_t *l = txt[0] ? fit_layer(&FIG_TYPE_TITLE_SMALL, sizes, 4, txt, max_w - iw - gap, &st) : NULL;
    float w = iw + (l ? gap + l->box_w : 0);
    if (!draw) return w;
    if (img) D->draw_image(f, a * (nd ? 0.5f : 1), x + iw / 2, cy, iw, D->image_ctx);
    else if (ic) fig_icon(f, D->icon, x + iw / 2, cy, iw, err ? ERR : nd ? FC[FC_DIM] : FC[FC_ACCENT], a);
    if (l) {
        float dt, dh;
        digit_box(&st, &dt, &dh);
        fig_layer(l, f, x + iw + gap, cy - dt - dh / 2, nd || D->tint == FIG_TINT_QUIET ? FC[FC_DIM] : err ? ERR : FC[FC_INK], a);
    }
    return w;
}

/// The Card face's chip: short text in a tonal pill, centred on (cx, cy).
static void render_chip(const fig_xf_t *f, float a, float cx, float cy, float max_w, const fig_comp_data_t *D)
{
    if (D->type == FIG_COMP_EMPTY) return;
    float w = render_inline(f, a, 0, cy, max_w - 32, D, 24, false), cw = 14 + w + 18;
    fig_rrect(f, cx - cw / 2, cy - 22, cw, 44, 22, FC[FC_CHIP], a);
    render_inline(f, a, cx - cw / 2 + 14, cy, max_w - 32, D, 24, true);
}

// ===== the time: one layer per character, so a changed digit rolls (old up and out, new up and in), clipped to its
// line box; the colon tucked in 2 px each side =====

static void time_strings(char *hm, size_t n, char *hh, char *mm)
{
    struct tm tm;
    if (!fig__clock_now(&tm)) { snprintf(hm, n, "--:--"); snprintf(hh, 4, "--"); snprintf(mm, 4, "--"); return; }
    int h = fig__clock_24h() ? tm.tm_hour : tm.tm_hour % 12 ? tm.tm_hour % 12 : 12;
    fig__clock_hm(&tm, hm, n, false);
    snprintf(hh, 4, "%02d", h % 100);               // Bold pads the hour (09 over 41), as Pixel's Bold
    snprintf(mm, 4, "%02d", tm.tm_min % 100);
}

static void roll_set(roll_t *R, const char *s, bool animate)
{
    if (!strcmp(R->cur, s)) return;
    if (animate && strlen(R->cur) == strlen(s) && R->cur[0]) {
        snprintf(R->old, sizeof R->old, "%s", R->cur);
        fig_spring_snap(&R->p, 0); fig_spring_to(&R->p, 1);
        R->rolling = true;
    } else { R->rolling = false; fig_spring_snap(&R->p, 1); }
    snprintf(R->cur, sizeof R->cur, "%s", s);
}

static float char_x(const fig_text_style_t *st, const char *s, int i, float left)
{
    float x = left + fig_text_width_n(st, s, i);
    for (int k = 0; k <= i && s[k]; k++) if (s[k] == ':') x -= k < i ? 4 : 2;
    return x;
}
static float str_w(const fig_text_style_t *st, const char *s)
{
    float w = fig_text_width(st, s);
    for (const char *p = s; *p; p++) if (*p == ':') w -= 4;
    return w;
}

static void draw_time(const fig_xf_t *f, float a, const fig_text_style_t *st, const roll_t *R, float top, fig_color_t col)
{
    const char *s = R->cur;
    // the prototype's line box (CSS: the font's ascent + descent centred in it) puts the baseline lower than Compose's
    // proportional rule (text.h): move the digits to where the layout has them (the roll's clip stays the line box)
    float as = fig_text_ascent(st), de = fig_text_descent(st), base_css = (st->line - as - de) / 2 + as, base = fig_text_baseline(st);
    float clipTop = top;
    top += base_css - base;
    float left = C - str_w(st, s) / 2;
    float p = R->rolling ? R->p.value : 1, dd = roundf(st->size * 0.32f);
    int cy0, cy1;
    gfx_cov_clip_get(&cy0, &cy1);
    int y0 = (int)floorf(FIG_Y(f, clipTop)), y1 = (int)ceilf(FIG_Y(f, clipTop + st->line));
    if (R->rolling) gfx_cov_clip(y0 > cy0 ? y0 : cy0, y1 < cy1 ? y1 : cy1);
    char ch[2] = { 0, 0 };
    for (int i = 0; s[i]; i++) {
        float x = char_x(st, s, i, left);
        ch[0] = s[i];
        bool changed = R->rolling && R->old[i] != s[i];
        if (!changed) { fig_text(st, ch, f, x, top, col, a); continue; }
        char oc[2] = { R->old[i], 0 };
        float ox = char_x(st, R->old, i, C - str_w(st, R->old) / 2);
        fig_text(st, oc, f, ox, top - p * dd, col, a * clamp01(1 - p * 1.6f));
        fig_text(st, ch, f, x, top + (1 - p) * dd, col, a * clamp01(p * 1.4f - 0.2f));
    }
    if (R->rolling) gfx_cov_clip(cy0, cy1);
}

/// The date: the day's name and its number in a tonal chip (as Pixel), centred on the face, its top at top.
static void draw_date(const fig_xf_t *f, float a, float top)
{
    time_t t = time(NULL);
    if (t < FIG_CLOCK_MIN) {                        // no time: the date's place says so, in tertiary (needs you)
        fig_text_style_t st = fig_text_scaled(&FIG_TYPE_TITLE_SMALL, 26.0f / 28);
        const fig_text_layer_t *l = fig_text_layer(&st, "Time not set", 0, 1, FIG_TEXT_LEFT);
        float dt, dh;
        digit_box(&st, &dt, &dh);
        if (l) fig_layer(l, f, C - l->box_w / 2, top + 18 - dt - dh / 2, TER, a);
        return;
    }
    struct tm tm;
    localtime_r(&t, &tm);
    static const char *DAYS[] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
    char dn[4];
    snprintf(dn, sizeof dn, "%d", tm.tm_mday);
    fig_text_style_t st = fig_text_scaled(&FIG_TYPE_TITLE_SMALL, 26.0f / 28);
    st.tracking = 1;
    const fig_text_layer_t *dl = fig_text_layer(&st, DAYS[tm.tm_wday], 0, 1, FIG_TEXT_LEFT);
    fig_text_style_t sn = fig_text_scaled(&FIG_TYPE_TITLE_SMALL, 26.0f / 28);
    const fig_text_layer_t *nl = fig_text_layer(&sn, dn, 0, 1, FIG_TEXT_LEFT);
    if (!dl || !nl) return;
    float chipW = nl->box_w + 16, w = dl->box_w + 10 + chipW, x = C - w / 2, cy = top + 18;
    dl = fig_text_layer(&st, DAYS[tm.tm_wday], 0, 1, FIG_TEXT_LEFT);
    float dt, dh;
    digit_box(&st, &dt, &dh);
    fig_layer(dl, f, x, cy - dt - dh / 2, FC[FC_INK], a);
    fig_rrect(f, x + dl->box_w + 10, top, chipW, 36, 10, FC[FC_CHIP], a);
    nl = fig_text_layer(&sn, dn, 0, 1, FIG_TEXT_LEFT);
    if (nl) fig_layer(nl, f, x + dl->box_w + 10 + 8, cy - dt - dh / 2, FC[FC_ONCHIP], a);
}

// ===== a face, drawn =====

static float wake_k(int i, float from) { return M.waking && M.wkOn[i] ? from + (1 - from) * M.wk[i].value : M.waking ? from : 1; }
static float wake_a(int i) { return M.waking ? clamp01((M.wkOn[i] ? M.wk[i].value : 0) * 1.3f) : 1; }
static fig_xf_t about(const fig_xf_t *f, float k, float px, float py) { return fig_xf_in(f, (fig_xf_t){ k, (px - C) * (1 - k), (py - C) * (1 - k) }); }

static void draw_hero(int fi, const fig_xf_t *f, float a)
{
    const fig_app_t *app = heroId[fi][0] ? hero_app(heroId[fi]) : NULL;
    const fig_face_hero_t *H = hero_of(app);
    if (!H) return;
    fig__set_theme(fig_theme_for_seed(fig_app_seed(app)));
    // its box only (shapes and text clipped to it)
    float x0 = FIG_X(f, HERO_X), y0 = FIG_Y(f, HERO_Y), x1 = FIG_X(f, HERO_X + HERO_W), y1 = FIG_Y(f, HERO_Y + HERO_H);
    if (H->draw) {
        // still only when the app says so: a neighbour in the picker is no exception (the hero draws its app's state
        // now, whatever the face's own motion does; a token for a moving hero skipped frames while it moved, and
        // Companion paged into the picker's middle showed a stale character, 2026-10-24)
        bool still = H->animating && !H->animating();
        int cy0, cy1;
        gfx_cov_clip_get(&cy0, &cy1);
        shape_clip((int)floorf(x0), (int)floorf(y0), (int)ceilf(x1), (int)ceilf(y1));
        gfx_cov_clip((int)floorf(y0) > cy0 ? (int)floorf(y0) : cy0, (int)ceilf(y1) < cy1 ? (int)ceilf(y1) : cy1);
        FIG_SEM({ char nm[40]; snprintf(nm, sizeof nm, "the hero of %s", app->id); host_sem_box_push(nm, x0, y0, x1, y1); });
        if (still) {
            // still: a token stands for it in the frame's hash, so an unchanged hero doesn't make every frame new
            const float v[6] = { x0, y0, x1, y1, a, (float)(heroVer & 0xFFFFFF) };
            gfx_hash_f(140, v, 6);
            gfx_hash_bytes(&app, sizeof app);                       // (the user may give the box to another app)
            gfx_hash_hold(true);
            if (!gfx_probing()) H->draw(f, a, HERO_X, HERO_Y, HERO_W, HERO_H);
            gfx_hash_hold(false);
        } else H->draw(f, a, HERO_X, HERO_Y, HERO_W, HERO_H);
        FIG_SEM(host_sem_box_pop());
        shape_clip_reset();
        gfx_cov_clip(cy0, cy1);
    }
    int tint = FIG_TINT_NORMAL;
    const char *cap = H->caption ? H->caption(&tint) : NULL;
    fig__set_theme(NULL);
    if (cap && cap[0]) {
        static const float SZ[] = { 24, 22, 20 };
        fig_text_style_t st;
        const fig_text_layer_t *l = fit_layer(&FIG_TYPE_TITLE_SMALL, SZ, 3, cap, 280, &st);   // (under the circles: wider than the box)
        if (l) fig_layer(l, f, C - l->box_w / 2, HERO_CAP_Y, tint == FIG_TINT_ATTENTION ? TER : tint == FIG_TINT_ERROR ? ERR : FC[FC_DIM], a);
    }
}

static void draw_ongoing(int fi, const fig_xf_t *f, float a, bool live)
{
    int i = ongoing_for(fi);
    const og_t *e = i >= 0 ? &og[i] : NULL;
    float k = 1;
    if (live) {
        k = ogScale.value;
        if (!e && ogSnapOn && fig_spring_moving(&ogScale)) e = &ogSnap;         // scaling out after it ended
    }
    if (!e || k <= 0.01f) return;
    const float cx = C, cy = 428;
    fig_xf_t g = about(f, k, cx, cy);
    const fig_theme_t *th = fig_theme_for_seed(fig_app_seed(e->app));
    fig_circle(&g, cx, cy, 18, FC[FC_DISK2], a);
    if (e->o.draw_icon) { fig__set_theme(th); e->o.draw_icon(&g, a, cx, cy, 36); fig__set_theme(NULL); }
    else if (e->o.icon <= 0 && e->app->icon_image) fig_app_icon(&g, a, e->app, cx, cy, 36);   // no icon of its own: the app's
    else fig_icon(&g, e->o.icon > 0 ? e->o.icon : FIG_ICON_PLAY, cx, cy, 22, FC[FC_ACCENT], a);
    float p = e->o.progress;
    if (p < 0) {
        float t = (float)fmod(fig_now(), 1000.0), an = t * 4.2f, len = 1.4f + 0.6f * sinf(t * 2.1f);
        fig_gfx_arc(FIG_X(&g, cx), FIG_Y(&g, cy), 23 * g.k, 4 * g.k, an, an + len, FC[FC_ACCENT], a);
    } else {
        fig_gfx_arc(FIG_X(&g, cx), FIG_Y(&g, cy), 23 * g.k, 4 * g.k, 0, 2 * PI_F, FC[FC_TRACK], a);
        fig_gfx_arc(FIG_X(&g, cx), FIG_Y(&g, cy), 23 * g.k, 4 * g.k, -PI_F / 2, -PI_F / 2 + 2 * PI_F * fmaxf(0.001f, fminf(0.999f, p)), FC[FC_ACCENT], a);
    }
}

/// One face through f at a. live: the face that shows (its motion: roll, wake, pops, the chip's scale); editing: the
/// editor's slot outlines.
static void draw_face(int fi, const fig_xf_t *f, float a, bool live, float outlineA)
{
    colours();
    const face_t *F = &FACES[fi];
    char hm[8], hh[4], mm[4];
    time_strings(hm, sizeof hm, hh, mm);
    roll_t tmp[2];
    const roll_t *R0 = &M.roll[0], *R1 = &M.roll[1];
    if (!live) {                                                  // a neighbour in the picker: no motion
        memset(tmp, 0, sizeof tmp);
        snprintf(tmp[0].cur, sizeof tmp[0].cur, "%s", fi == F_BOLD ? hh : hm);
        snprintf(tmp[1].cur, sizeof tmp[1].cur, "%s", mm);
        R0 = &tmp[0]; R1 = &tmp[1];
    }
    float tk = live ? wake_k(0, 0.94f) : 1;
    bool known = fig__clock_known();
    fig_color_t ink = known ? FC[FC_INK] : FC[FC_DIM], bold = known ? FC[FC_BOLD] : FC[FC_DIM];
    switch (fi) {
    case F_MODULAR: {
        fig_xf_t g = about(f, tk, C, 167);
        draw_date(&g, a, 62);
        draw_time(&g, a, &FIG_TYPE_FACE_MODULAR, R0, 100, ink);
        break;
    }
    case F_BOLD: {
        fig_xf_t g = about(f, tk, C, 233);
        draw_time(&g, a, &FIG_TYPE_FACE_BOLD, R0, 24, bold);
        draw_time(&g, a, &FIG_TYPE_FACE_BOLD, R1, 250, bold);
        break;
    }
    case F_COMPANION: {
        fig_xf_t g = about(f, tk, C, 143);
        draw_date(&g, a, 58);
        draw_time(&g, a, &FIG_TYPE_FACE_COMPANION, R0, 84, ink);
        break;
    }
    case F_CARD: {
        fig_xf_t g = about(f, tk, C, 188);
        fig_rrect(&g, 75, 88, 316, 200, 60, FC[FC_DISK], a);
        draw_date(&g, a, 102);
        draw_time(&g, a, &FIG_TYPE_FACE_CARD, R0, 136, ink);
        break;
    }
    }
    // the slots
    for (int si = 0; si < F->n; si++) {
        const slot_t *s = &F->s[si];
        slotc_t *c = &SC[fi * 3 + si];
        fig_comp_data_t D;
        effective(&c->d, &D);
        float sk = live ? wake_k(1 + si, 0.8f) : 1, sa = a * (live ? wake_a(1 + si) : 1);
        if (sa <= 0.004f) continue;
        if (s->shape == SH_CIRCLE) {
            float sx = slot_x(fi, si);
            fig_xf_t g = about(f, sk, sx, s->y);
            render_circle(&g, sa, sx, s->y, s->d, &D, live ? c : NULL);
            if (live && M.pressedSlot == si && D.type != FIG_COMP_EMPTY) fig_circle(&g, sx, s->y, s->d / 2, FC[FC_INK], sa * FIG_STATE_PRESSED);
        } else if (s->shape == SH_CHIP) {
            fig_xf_t g = about(f, sk, s->x, s->y);
            render_chip(&g, sa, s->x, s->y, s->d, &D);
        }
        // (Bold's inline slot: with its date row, below)
    }
    if (fi == F_BOLD) {
        // the middle row: the date and the slot, centred together (22 px apart)
        time_t t = time(NULL);
        struct tm tm;
        localtime_r(&t, &tm);
        static const char *DAYS[] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
        char ds[16] = "";
        if (t >= FIG_CLOCK_MIN) snprintf(ds, sizeof ds, "%s %d", DAYS[tm.tm_wday], tm.tm_mday);
        else snprintf(ds, sizeof ds, "TIME NOT SET");      // (in tertiary: needs you)
        fig_text_style_t st = FIG_TYPE_TITLE_MEDIUM;
        st.tracking = 1;
        const fig_text_layer_t *dl = ds[0] ? fig_text_layer(&st, ds, 0, 1, FIG_TEXT_LEFT) : NULL;
        fig_comp_data_t D;
        effective(&SC[fi * 3].d, &D);
        float sw = render_inline(f, a, 0, 227, 150, &D, 28, false), dw = dl ? dl->box_w : 0;
        float w = dw + (sw > 0 && dw > 0 ? 22 : 0) + sw, x = C - w / 2;
        if (dl) {
            float dt, dh;
            digit_box(&st, &dt, &dh);
            dl = fig_text_layer(&st, ds, 0, 1, FIG_TEXT_LEFT);
            fig_layer(dl, f, x, 227 - dt - dh / 2, t >= FIG_CLOCK_MIN ? FC[FC_INK] : TER, a);
        }
        float sk = live ? wake_k(1, 0.8f) : 1, sa = a * (live ? wake_a(1) : 1);
        fig_xf_t g = about(f, sk, x + w - sw / 2, 227);
        if (sw > 0) render_inline(&g, sa, x + w - sw, 227, 150, &D, 28, true);
    }
    if (F->hero) {
        float hk = live ? wake_k(4, 0.9f) : 1;
        fig_xf_t g = about(f, hk, HERO_X + HERO_W / 2, HERO_Y + HERO_H / 2);
        draw_hero(fi, &g, a);
    }
    // the OS's layer: the unread dot at 9 o'clock, the ongoing activity at 6
    if (fig_notes_unread() > 0) fig_circle(f, 16, C, 6, TER, a);
    if (live || fi != curFace) draw_ongoing(fi, f, a, live);
    // the editor: the slots outlined, dashed (the hero's in tertiary)
    if (outlineA > 0.004f) {
        const fig_theme_t *th = fig_theme_for_seed(fig_system_seed());
        for (int si = 0; si < F->n; si++) {
            const slot_t *s = &F->s[si];
            if (s->shape == SH_CIRCLE) dashed_ring(f, a * outlineA * 0.8f, s->x, s->y, s->d / 2 + 4.5f, th->primary);
            else if (s->shape == SH_CHIP) dashed_rrect(f, a * outlineA * 0.8f, s->x - s->d / 2 - 3, s->y - 27, s->d + 6, 54, 27, th->primary);
            else dashed_rrect(f, a * outlineA * 0.8f, C - 120, s->y - 27, 240, 54, 17, th->primary);
        }
        if (F->hero) dashed_rrect(f, a * outlineA * 0.8f, HERO_X - 3, HERO_Y - 3, HERO_W + 6, HERO_H + 36 + 6, 28, TER);
    }
}

// ===== the screen's part (home.c calls these for the face page) =====

static int offeredIdx(int fi, const int *off, int n) { for (int i = 0; i < n; i++) if (off[i] == fi) return i; return 0; }

void fig__face_draw(const fig_xf_t *f, float a)
{
    init();
    if (!SC) return;
    float z = clamp01(M.zoom.value), ek = M.editK.value;
    if (M.mode == 0 && z > 0.999f && ek < 0.001f) { draw_face(curFace, f, a, true, 0); return; }
    // the picker (faces at 0.6, side by side) and the editor (the face at 0.86 with its slots outlined)
    int off[MAXOFFER], n = offered(off);
    float k = lerpf(1, 0.6f, 1 - z), gap = 466 * k + 22;
    const fig_theme_t *th = fig_theme_for_seed(fig_system_seed());
    for (int i = 0; i < n; i++) {
        int fi = off[i];
        float o = (i - M.pos.value) * gap;
        if (fabsf(o) >= 466) continue;
        if (z > 0.999f && fi != curFace) continue;
        float kk = k * (1 - 0.14f * ek), ty = -18 * ek - 44 * (1 - z);
        fig_xf_t g = fig_xf_in(f, (fig_xf_t){ kk, o, ty });
        if (z < 0.999f) {
            float rr = 233 * kk + 3 * f->k;
            fig_gfx_arc(FIG_X(f, C + o), FIG_Y(f, C + ty), rr, 6 * f->k, 0, 2 * PI_F, fi == curFace ? th->surfaceContainerHigh : th->surfaceContainerLow, a);
        }
        if (fi >= NFACES) {                                       // an app as the face: its face screen, small
            const fig_app_t *ap = fig_app_at(fi - NFACES);
            if (ap && ap->face_screen && ap->face_screen->draw) {
                fig__set_theme(fig_theme_for_seed(fig_app_seed(ap)));
                shape_clip((int)FIG_X(&g, 0), (int)FIG_Y(&g, 0), (int)FIG_X(&g, FIG_REF_W) + 1, (int)FIG_Y(&g, FIG_REF_H) + 1);
                shape_clip_round(true);
                ap->face_screen->draw(&g, a);
                shape_clip_reset();
                fig__set_theme(NULL);
            }
            continue;
        }
        draw_face(fi, &g, a, fi == curFace, fi == curFace ? ek : 0);
    }
    if (M.mode == 1 || z < 0.999f) {                             // the face's name over the picker
        int i = (int)roundf(clamp01(M.pos.value / fmaxf(1, n - 1)) * (n - 1));
        if (i >= 0 && i < n) {
            fig__set_theme(th);
            fig_text_c(&FIG_TYPE_TITLE_SMALL, entry_name(off[i]), f, C, 10, th->onSurface, a * (1 - z));
            fig__set_theme(NULL);
        }
    }
    if (ek > 0.004f) {
        fig__set_theme(th);
        fig_text_c(&FIG_TYPE_BODY_MEDIUM, "Tap a slot", f, C, 412, th->onSurfaceVariant, a * ek);
        fig__set_theme(NULL);
    }
}

void fig__face_step(float dt, bool visible)
{
    init();
    if (!SC) return;
    // the minute: the digits roll (on the face that shows)
    char hm[8], hh[4], mm[4];
    time_strings(hm, sizeof hm, hh, mm);
    bool anim = visible && M.mode == 0;
    roll_set(&M.roll[0], curFace == F_BOLD ? hh : hm, anim && M.roll[0].cur[0]);
    roll_set(&M.roll[1], mm, anim && M.roll[1].cur[0]);
    for (int i = 0; i < 2; i++) if (M.roll[i].rolling && !fig_spring_step(&M.roll[i].p, dt)) M.roll[i].rolling = false;
    // the slots: asked again when a provider says so, once a second, and when the minute changes
    time_t t = time(NULL);
    int minute = (int)(t / 60);
    double now = fig_now();
    bool tick = now - M.secT >= 5;
    if (tick) M.secT = now;
    if (minute != M.lastMin) { M.lastMin = minute; dirtyAll = true; }
    if (dirtyAll || ndirty) refresh(false);
    // the shown face (and the picker's neighbours) asked again every 5 s: providers that never say they changed (the
    // battery's level) stay current; a slot past its valid_until is asked once more before it shows "--" (Wear asks
    // again at expiry), so a provider that extends its validity needs no call of its own
    for (int fi = 0; fi < NFACES; fi++) {
        if (fi != curFace && M.mode != 1) continue;
        for (int si = 0; si < FACES[fi].n; si++) {
            slotc_t *c = &SC[fi * 3 + si];
            bool expired = c->d.valid_until > 0 && now >= c->d.valid_until && !c->expiredAsked;
            if (tick || expired) { query(fi, si); c->expiredAsked = expired && c->d.valid_until > 0 && now >= c->d.valid_until; }
        }
    }
    for (int si = 0; si < FACES[curFace].n; si++) { slotc_t *c = &SC[curFace * 3 + si]; fig_spring_step(&c->arc, dt); fig_spring_step(&c->pop, dt); }
    // the ongoing chip: scales in for a new one, out when it ends (drawn from a snapshot while it goes)
    ongoing_timeouts();
    int oi = ongoing_for(curFace);
    const fig_app_t *oa = oi >= 0 ? og[oi].app : NULL;
    if (oa != ogShown) {
        if (oi >= 0) { fig_spring_to(&ogScale, 1); if (!visible) fig_spring_snap(&ogScale, 1); }
        else { fig_spring_to(&ogScale, 0); if (!visible) fig_spring_snap(&ogScale, 0); }
        ogShown = oa;
    }
    if (oi >= 0) { ogSnap = og[oi]; ogSnapOn = true; }
    fig_spring_step(&ogScale, dt);
    // wake
    if (M.waking) {
        M.wakeT += dt;
        static const float DELAY[5] = { 0, 0.06f, 0.105f, 0.15f, 0.04f };
        bool any = false;
        for (int i = 0; i < 5; i++) {
            if (!M.wkOn[i] && M.wakeT >= DELAY[i]) { M.wkOn[i] = true; fig_spring_init(&M.wk[i], 0, FIG_SPRING_WEAR_STANDARD_DEFAULT_SPATIAL, 0.001f); fig_spring_to(&M.wk[i], 1); }
            if (!M.wkOn[i]) any = true;
            else if (fig_spring_step(&M.wk[i], dt)) any = true;
        }
        if (!any) M.waking = false;
    }
    // the picker and the editor
    fig_spring_step(&M.zoom, dt);
    if (!M.dragging) fig_spring_step(&M.pos, dt);
    fig_spring_step(&M.editK, dt);
    // long press on the face: the picker
    if (M.down && !M.lpFired && M.mode == 0 && visible && now - M.downT >= 0.5) {
        M.lpFired = true; M.pressedSlot = -1;
        fig__face_picker();
    }
}

void fig__face_wake(void)
{
    init();
    if (M.mode != 0 || fig_nav_top() != fig_nav_root() || fig__home_page() != FIG_PAGE_FACE) return;
    M.waking = true; M.wakeT = 0;
    memset(M.wkOn, 0, sizeof M.wkOn);
}

bool fig__face_editing(void) { return Mp && M.mode != 0; }

static const fig_app_t *faceApp;
static bool faceAppRead;
static bool faceLent;              // an app is the face, and the face screen is the root only while the picker shows
static int shown_entry(void)       // the entry the picker starts on: the app that is the face, else the face
{
    const fig_app_t *fa = fig_face_app();
    for (int i = 0; fa && i < fig_app_count(); i++) if (fig_app_at(i) == fa) return NFACES + i;
    return curFace;
}

void fig__face_picker(void)
{
    init();
    if (M.mode != 0) return;
    int off[MAXOFFER], n = offered(off);
    M.mode = 1;
    fig_spring_to(&M.zoom, 0);
    fig_spring_snap(&M.pos, offeredIdx(shown_entry(), off, n));
    fig_sfx(FIG_SFX_CLICK);
}

void fig__face_leave(void)
{
    if (!Mp || M.mode == 0) return;
    M.mode = 0;
    fig_spring_to(&M.zoom, 1); fig_spring_to(&M.editK, 0);
    int off[MAXOFFER], n = offered(off);
    fig_spring_to(&M.pos, offeredIdx(curFace, off, n));
    if (faceLent) {                // put away without a choice: the app is the face again
        faceLent = false;
        if (faceApp) nav_set_root(faceApp->face_screen);
    }
}

/// The picker from anywhere (Settings › Face, the power menu's Change face): home, then the picker. When an app is the
/// face, the face screen stands in as the root while the picker shows; put away without a choice, the app is back.
void fig__face_change(void)
{
    init();
    fig_dialogs_close_now();
    const fig_app_t *fa = fig_face_app();
    if (fa && fig_nav_root() == fa->face_screen) { faceLent = true; nav_set_root(&FIG_SCREEN_FACE); }
    fig_nav_jump(NULL);
    fig__home_reset();             // (calls leave: faceLent stays, mode is 0 already)
    fig__face_picker();
}

/// The face's name as the picker says it (an app's name when it is the face): Settings › Face.
const char *fig__face_name(void)
{
    init();
    const fig_app_t *fa = fig_face_app();
    return fa ? fa->name : FACES[curFace].name;
}

/// A watch face chosen in the picker or its editor: no app is the face any more.
static void face_chosen(void)
{
    faceLent = false;
    if (faceApp) { faceApp = NULL; settings_set("face.app", ""); nav_set_root(&FIG_SCREEN_FACE); }
}

static void set_face(int fi)
{
    if (fi == curFace) return;
    curFace = fi;
    settings_set("face", FACES[fi].code);
    M.roll[0].cur[0] = M.roll[1].cur[0] = 0;          // the new face's time, without a roll
    dirtyAll = true;
}

const char *fig__face_edge(int *icon, bool *tonal)
{
    if (!Mp || M.mode != 1) return NULL;
    int off[MAXOFFER], n = offered(off), i = (int)roundf(M.pos.value);
    if (i < 0 || i >= n || off[i] >= NFACES) return NULL;          // an app as the face has no slots
    *icon = FIG_ICON_EDIT; *tonal = true;
    return "Edit";
}
void fig__face_edge_tap(void)
{
    if (!Mp || M.mode != 1) return;
    int off[MAXOFFER], n = offered(off);
    int i = (int)roundf(M.pos.value);
    if (i < 0 || i >= n || off[i] >= NFACES) return;
    set_face(off[i]);
    face_chosen();
    M.mode = 2;
    fig_spring_to(&M.zoom, 1); fig_spring_to(&M.editK, 1);
    fig_spring_to(&M.pos, offeredIdx(curFace, off, n));
}

// the slot under a point of the face as it shows (slot index, 3: the hero, −1: none)
static int slot_at(int fi, float x, float y, float k, float ty)
{
    float X = (x - C) / k + C, Y = (y - C - ty) / k + C;
    const face_t *F = &FACES[fi];
    for (int si = 0; si < F->n; si++) {
        const slot_t *s = &F->s[si];
        float hw, hh, sx = slot_x(fi, si);
        if (s->shape == SH_CIRCLE) hw = hh = s->d / 2 + 14;
        else { hw = s->d / 2 + 14; hh = 34; if (s->shape == SH_INLINE) { sx = C; hw = 140; } }
        if (fabsf(X - sx) < hw && fabsf(Y - s->y) < hh) return si;
    }
    if (F->hero && X > HERO_X && X < HERO_X + HERO_W && Y > HERO_Y && Y < HERO_Y + HERO_H + 36) return 3;
    return -1;
}

extern const fig_screen_t FIG_SCREEN_COMPLICATIONS;

static void open_slot(int fi, int si, float x, float y)
{
    slotc_t *c = &SC[fi * 3 + si];
    fig_comp_data_t D;
    effective(&c->d, &D);
    if (D.type == FIG_COMP_EMPTY || c->prov < 0) return;
    const reg_t *r = &reg[c->prov];
    fig_sfx(FIG_SFX_CLICK);
    if (D.on_tap) { D.on_tap(D.tap_ctx); return; }
    if (r->p->on_tap) { r->p->on_tap(); return; }
    if (r->app && r->app->on_open) { const slot_t *s = &FACES[fi].s[si]; fig_nav_open_from(s->shape == SH_INLINE ? x : slot_x(fi, si), s->y, s->shape == SH_CIRCLE ? s->d / 2 : 30); r->app->on_open(); }
}

bool fig__face_tap(float x, float y)
{
    init();
    if (M.lpFired) { M.lpFired = false; return true; }          // the long press's own lift
    if (M.mode == 1) {                                          // the picker: the face in the middle is the face
        if (fabsf(x - C) < 170 && y < 360) {
            int off[MAXOFFER], n = offered(off), i = (int)roundf(M.pos.value);
            fig_sfx(FIG_SFX_CLICK);
            if (i >= 0 && i < n && off[i] >= NFACES) { faceLent = false; fig__face_leave(); fig_face_app_set(fig_app_at(off[i] - NFACES), true); return true; }
            if (i >= 0 && i < n) { set_face(off[i]); face_chosen(); }
            fig__face_leave();
        }
        return true;
    }
    if (M.mode == 2) {                                          // the editor: a slot opens its provider list
        int si = slot_at(curFace, x, y, 0.86f, -18);
        if (si >= 0) {
            M.listFace = curFace; M.listSlot = si == 3 ? -1 : si;
            fig_sfx(FIG_SFX_CLICK);
            fig_nav_push(&FIG_SCREEN_COMPLICATIONS, FIG_ENTER_PUSH);
        } else if (y > 400 || y < 60) { fig_sfx(FIG_SFX_CLICK); fig__face_leave(); }
        return true;
    }
    int si = slot_at(curFace, x, y, 1, 0);
    if (si == 3) {
        const fig_app_t *app = heroId[curFace][0] ? hero_app(heroId[curFace]) : NULL;
        const fig_face_hero_t *H = hero_of(app);
        if (!H) return false;
        fig_sfx(FIG_SFX_CLICK);
        if (H->on_tap) H->on_tap();
        else if (app->on_open) { fig_nav_open_from(HERO_X + HERO_W / 2, HERO_Y + HERO_H / 2, 70); app->on_open(); }
        return true;
    }
    if (si >= 0) {
        const slot_t *s = &FACES[curFace].s[si];
        // circles: only on the disc (the slot's box corners are the face's)
        if (s->shape == SH_CIRCLE && hypotf(x - slot_x(curFace, si), y - s->y) > s->d / 2 + 8) return false;
        fig_comp_data_t D;
        effective(&SC[curFace * 3 + si].d, &D);
        if (D.type == FIG_COMP_EMPTY) return false;
        open_slot(curFace, si, x, y);
        return true;
    }
    int oi = ongoing_for(curFace);
    if (oi >= 0 && hypotf(x - C, y - 428) < 40) {
        fig_sfx(FIG_SFX_CLICK);
        if (og[oi].o.on_tap) og[oi].o.on_tap();
        else if (og[oi].app->on_open) { fig_nav_open_from(C, 428, 18); og[oi].app->on_open(); }
        return true;
    }
    if (!fig__clock_known() && !fig_face_app()) {            // no time: the face says so, and a tap sets it
        extern const fig_screen_t FIG_SCREEN_DATETIME;
        fig_sfx(FIG_SFX_CLICK);
        fig_nav_push(&FIG_SCREEN_DATETIME, FIG_ENTER_PUSH);
        return true;
    }
    return false;
}

void fig__face_press(float x, float y, bool down)
{
    init();
    if (down) {
        M.down = true; M.downT = fig_now(); M.downX = x; M.downY = y; M.lpFired = false;
        if (M.mode == 0) {
            int si = slot_at(curFace, x, y, 1, 0);
            M.pressedSlot = si >= 0 && si < 3 && FACES[curFace].s[si].shape == SH_CIRCLE && hypotf(x - FACES[curFace].s[si].x, y - FACES[curFace].s[si].y) <= FACES[curFace].s[si].d / 2 + 8 ? si : -1;
        }
    } else { M.down = false; M.pressedSlot = -1; }
}

bool fig__face_drag(int phase, int axis, float dx, float dy, float v)
{
    if (!Mp || M.mode == 0) return false;
    M.down = false; M.pressedSlot = -1;
    int off[MAXOFFER], n = offered(off);
    if (M.mode == 1) {                                          // the picker pages the faces (the pager's spring)
        float gap = 466 * 0.6f + 22;
        if (phase == FIG_DRAG_BEGIN) { if (axis != 0) return true; M.dragging = true; M.dragP0 = M.pos.value; return true; }
        if (!M.dragging) return true;
        float p = M.dragP0 - dx / gap;
        if (p < -0.3f) p = -0.3f;
        if (p > n - 0.7f) p = n - 0.7f;
        if (phase == FIG_DRAG_MOVE) { fig_spring_snap(&M.pos, p); return true; }
        M.dragging = false;
        int i = (int)roundf(p);
        if (fabsf(v) > 500) i = v < 0 ? (int)ceilf(p) : (int)floorf(p);
        if (i < 0) i = 0;
        if (i > n - 1) i = n - 1;
        M.pos.velocity = -v / gap;
        fig_spring_to(&M.pos, (float)i);
        M.pos.resting = false;
        return true;
    }
    // the editor: a swipe right puts it away
    if (phase == FIG_DRAG_END && axis == 0 && dx > 80) { fig_sfx(FIG_SFX_CLICK); fig__face_leave(); }
    return true;
}

/// The slots' choices read from the settings again (after a provider list, or a console "set fc.…").
void fig__face_reload(void) { asgVer = (uint32_t)-1; dirtyAll = true; heroVer++; }

// ===== the provider list (a list screen pushed from the editor; the current one checked; Nothing last) =====

typedef struct { fig_list_t *L; const void *prov[FIG_LIST_MAX]; char head[32]; const void *cur; } plist_t;   // providers (or apps, for the hero): pointers, not indices
static plist_t *PL;                // PSRAM

static const char *slot_label(void) { return M.listSlot < 0 ? "Hero" : FACES[M.listFace].s[M.listSlot].label; }

static const fig_app_t *owner_of(const fig_comp_provider_t *p)
{
    reg_build();
    for (int i = 0; i < nreg; i++) if (reg[i].p == p) return reg[i].app;
    return NULL;
}

static void pl_item(fig_list_t *L, int i, const fig_xf_t *f, float a, float w, float h, float r, bool pressed)
{
    if (i == 0) { fig_list_header(f, a, PL->head, w / 2, 32); return; }
    const void *p = PL->prov[i];
    const char *name = "Nothing", *by = NULL;
    if (M.listSlot < 0) { if (p) name = ((const fig_app_t *)p)->name; }
    else if (p) {
        const fig_comp_provider_t *pr = p;
        const fig_app_t *ap = owner_of(pr);
        name = pr->name; by = ap ? ap->name : "System";
        if (!strcmp(by, name)) by = NULL;                       // (Timer by Timer: once)
    }
    bool cur = PL->cur == p;
    fig_button_t b = { .icon = -1, .label = name, .sub = by, .kind = cur ? FIG_BTN_TONAL : FIG_BTN_CONTAINER, .trailing = cur ? FIG_TRAIL_CHECK : FIG_TRAIL_NONE };
    fig_button_draw(f, a, &b, 0, 0, w, h, r, 1, pressed);
}

static void pl_enter(void)
{
    if (!PL) PL = heap_caps_calloc(1, sizeof(plist_t), MALLOC_CAP_SPIRAM);
    if (!PL) return;
    if (!PL->L) PL->L = fig_list_alloc();
    if (!PL->L) return;
    resolve();                                                  // (the registry as it is now)
    fig_list_t *L = PL->L;
    snprintf(PL->head, sizeof PL->head, "%s slot", slot_label());
    L->n = 1; L->h[0] = FIG_LIST_HEADER_H; L->w[0] = FIG_LIST_HEADER_W; L->r0[0] = 0;
    fig_button_t b = { .icon = -1, .label = "Battery", .sub = "System" };
    int16_t rowH = (int16_t)fig_button_height(&b, FIG_ROW_W);
    if (M.listSlot < 0) {
        PL->cur = heroId[M.listFace][0] ? hero_app(heroId[M.listFace]) : NULL;
        for (int i = 0; i < fig_app_count() && L->n < FIG_LIST_MAX - 1; i++) {
            const fig_app_t *ap = fig_app_at(i);
            if (!hero_of(ap)) continue;
            PL->prov[L->n] = ap; L->h[L->n] = rowH; L->w[L->n] = FIG_ROW_W; L->r0[L->n] = FIG_RADIUS_L; L->n++;
        }
    } else {
        const slot_t *s = &FACES[M.listFace].s[M.listSlot];
        int cp = SC[M.listFace * 3 + M.listSlot].prov;
        PL->cur = cp >= 0 ? reg[cp].p : NULL;
        for (int i = 0; i < nreg && L->n < FIG_LIST_MAX - 1; i++) {
            bool ok = false;
            for (int j = 0; j < 3 && s->order[j]; j++) ok |= provides(reg[i].p, s->order[j]);
            if (!ok) continue;
            PL->prov[L->n] = reg[i].p; L->h[L->n] = rowH; L->w[L->n] = FIG_ROW_W; L->r0[L->n] = FIG_RADIUS_L; L->n++;
        }
    }
    b.sub = NULL;
    PL->prov[L->n] = NULL; L->h[L->n] = (int16_t)fig_button_height(&b, FIG_ROW_W); L->w[L->n] = FIG_ROW_W; L->r0[L->n] = FIG_RADIUS_L; L->n++;   // Nothing
    L->draw = pl_item;
    fig_list_reset(L, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, false);
}
static void pl_step(float dt) { if (PL && PL->L) fig_list_step(PL->L, dt); }
static void pl_draw(const fig_xf_t *f, float a) { if (PL && PL->L) fig_list_draw(PL->L, f, a); }
static void pl_press(float x, float y, bool down) { if (PL && PL->L) { fig_list_press(PL->L, x, y, down); if (PL->L->pressed == 0) PL->L->pressed = -1; } }
static void pl_tap(float x, float y)
{
    if (!PL || !PL->L) return;
    int i = fig_list_hit(PL->L, x, y);
    if (i < 1 || i >= PL->L->n) return;
    const void *p = PL->prov[i];
    char k[16];
    fig_sfx(FIG_SFX_CLICK);
    if (M.listSlot < 0) {
        slot_key(k, sizeof k, M.listFace, "hero");
        settings_set(k, p ? ((const fig_app_t *)p)->id : "none");
    } else {
        slot_key(k, sizeof k, M.listFace, FACES[M.listFace].s[M.listSlot].id);
        settings_set(k, p ? ((const fig_comp_provider_t *)p)->id : "none");
    }
    fig__face_reload();
    fig_nav_back();
}
static bool pl_drag(int phase, int axis, float dx, float dy, float v) { return PL && PL->L ? fig_list_drag(PL->L, phase, axis, dy) : false; }

const fig_screen_t FIG_SCREEN_COMPLICATIONS = { .name = "complications", .time = true, .enter = pl_enter, .step = pl_step,
    .draw = pl_draw, .press = pl_press, .tap = pl_tap, .drag = pl_drag };

// ===== the console: face md|bd|co|cd, the picker, the editor (the developer kit's words; scenarios use them too) =====
// (face.c's state for tests: fig__face_set)
void fig__face_set(const char *code)
{
    init();
    for (int i = 0; i < NFACES; i++) if (!strcmp(code, FACES[i].code)) { set_face(i); fig__face_leave(); fig_spring_snap(&M.zoom, 1); fig_spring_snap(&M.editK, 0); }
}

// ===== an app as the watch face (fig_app_t.face_screen; setting "face.app"): the root of the stack becomes its screen,
// so home, the top button from an app and the launcher's back go there =====


const fig_app_t *fig_face_app(void)
{
    if (!faceAppRead) {
        faceAppRead = true;
        char b[24] = "";
        if (settings_get("face.app", b, sizeof b) && b[0])
            for (int i = 0; i < fig_app_count(); i++) { const fig_app_t *a = fig_app_at(i); if (a->face_screen && !strcmp(a->id, b)) faceApp = a; }
    }
    return faceApp;
}

void fig_face_app_set(const fig_app_t *app, bool on)
{
    fig_face_app();
    if (on && (!app || !app->face_screen)) return;
    if (!on && app && faceApp != app) return;                    // it wasn't the face
    faceApp = on ? app : NULL;
    faceLent = false;
    settings_set("face.app", on ? app->id : "");
    nav_set_root(on ? app->face_screen : &FIG_SCREEN_FACE);
    if (!on) fig__face_leave();
}

static struct { const fig_app_t *app; void (*cb)(bool); } ask;
static void ask_key(char *k, size_t n, const fig_app_t *a) { snprintf(k, n, "fa.%.12s", a->id); }
static void ask_answer(bool yes)
{
    char k[16];
    ask_key(k, sizeof k, ask.app);
    settings_set(k, yes ? "y" : "n");
    if (yes) fig_face_app_set(ask.app, true);
    if (ask.cb) ask.cb(yes);
}
static void ask_yes(void *c) { (void)c; ask_answer(true); }
static void ask_no(void *c) { (void)c; ask_answer(false); }

void fig_face_app_request(const fig_app_t *app, void (*on_answer)(bool yes))
{
    if (!app || !app->face_screen) { if (on_answer) on_answer(false); return; }
    char k[16], v[4] = "";
    ask_key(k, sizeof k, app);
    if (settings_get(k, v, sizeof v) && v[0]) {                  // asked before: the answer stands
        bool yes = v[0] == 'y';
        if (yes && fig_face_app() != app) fig_face_app_set(app, true);
        if (on_answer) on_answer(yes);
        return;
    }
    ask.app = app; ask.cb = on_answer;
    char title[64], text[160];
    snprintf(title, sizeof title, "Use %s as the face?", app->name);
    const char *key = BOARD_IS_STOPWATCH ? "yellow A" : "the top button";
    snprintf(text, sizeof text, "Home and %s open %s. Change it in Settings, Apps.", key, app->name);
    fig_alert_open(&(fig_alert_t){ .app = NULL, .icon = FIG_ICON_APPS, .title = title, .text = text, .on_confirm = ask_yes, .on_dismiss = ask_no });
}

/// At boot, after the apps started: the app the user made the face, if it's still there.
void fig__face_boot(void)
{
    const fig_app_t *a = fig_face_app();
    if (a) nav_set_root(a->face_screen);
}
