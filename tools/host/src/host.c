// figos-host: the firmware (figOS, its apps, main.c's app_main and the OS's frame loop) on the Mac.
//
//   figos-host run SCENARIO --out DIR [--seed N] [--check] [--fresh] [--hashes FILE] [--dump-frame K]...
//   figos-host sheet --out FILE.png [--seed N]
//   figos-host compare A.png B.png DIFF.png [--tol T] [--max FRACTION]
//
// run: main.c's app_main runs as the "main" task, against the scripted board (board_host.c); the scenario (README)
// moves the fake clock and the inputs. --check verifies, every frame, that the buffer about to be drawn is all black
// after gfx_begin (nothing left from two frames back), and that the firmware logged no error.
// --fresh clears the whole buffer and resends the whole frame every frame: the reference a damage-limited run must
// match (tools/host/test.sh compares the two runs' --hashes).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "board.h"
#include "console.h"
#include "esp_rom_crc.h"
#include "gfx.h"
#include "host.h"
#include "host_ext.h"
#include "third_party/stb_truetype.h"
#include "fig_os.h"
#include "fig_home.h"
#include "textview.h"
#include "host_sem.h"
#include "host_colour.h"
#include <setjmp.h>

void app_main(void);
int host_sim(const char *scenario);            // sim.c
void host_sim_opt(const char *kv);
time_t host_time(time_t *out);
extern const uint8_t sans_ttf[] asm("_binary_MonaSans_Medium_ttf_start");

#define NPX (FIG_W * FIG_H)

static struct {
    const char *out;
    bool check, fresh;
    FILE *hashes;
    int dump[64], ndump;
    const char *record;            // every frame as DIR/f00001.png … (for a GIF or a video)
    int record_every, recorded;
    const char *report;            // the frame and memory numbers as JSON
    bool budget;                   // fail the run when a budget is broken
    bool os_budget;                // --os-budget: the OS's motion is a budget too (figOS's own make test)
    const char *os_baseline;       // --os-baseline FILE: each scenario's OS motion when it was written (os-motion.txt)
    const char *os_record;         // --os-record FILE: this run's OS motion appended as its line
    bool glass;                    // --glass: shots also as NAME.glass.png through the glass view (uncalibrated)
    bool pace;                     // --pace: frames start on the board's refresh edges, k periods apart (the cost model's)
    FILE *frames;                  // --frames FILE: each frame's numbers (the cost model's inputs), for `figos-host model`
    const char *allow[4];          // --allow FILE: problems the checks find that are accepted, each with the reason (a design call)
    int nallow;
    const char *contact;           // the shots, in order, on one sheet
    int contact_div;               // --contact-scale 1: full scale (each panel pixel a sheet pixel: the dither's grain shows); 2: half
    bool leds;                     // on a board with "leds" (on unless --no-leds or `leds off`): shots also as NAME.leds.png, the
                                   // panel with the LEDs glowing round it at their places (leds_view.c), and the contact sheet's
                                   // and films' cells that way; the shot NAME.png (the goldens) stays the panel alone
} opt = { .record_every = 1, .contact_div = 2, .leds = true };
static jmp_buf *bad_jmp;           // the simulator's commands: a bad line is an error reply, not an exit
static char bad_msg[160];
static int frame;
static uint8_t last_rgb[NPX * 3];            // the frame as it was handed to gfx_end
static struct { int staleFrames, stalePx, firstStale; } chk = { .firstStale = -1 };
static long sentPx;

static bool layoutDue;                             // a frame was drawn since the last layout check
static int layoutFails, layoutAllowed, layoutChecked;
static int colourFails, colourAllowed;
static void layout_check(void);
static void colour_shot(const char *name, const uint8_t *panel, const uint8_t *frame888);
static void host_shot_keep(const char *name, const uint8_t *rgb);
static bool compose(const char *path, const char *title, uint8_t **imgs, char (*labels)[32], int n, int cols, int div, const int *hs);
static uint8_t *leds_image(const uint8_t *rgb, int *h);
static void frame_stats(double draw_us, int px);
/// The frame task's own CPU time (not the wall clock: the Mac pausing the thread isn't the firmware's cost).
double host_thread_us(void);                     // src/thread_clock.c (sem.c's bookkeeping, taken out below, reads it too)
static double mono_us(void) { return host_thread_us(); }
static double drawT0, semUs0;
static int appOpenedAt = -1;                     // the frame the first "open" happened at (the app's memory from there)
static size_t heapAtOpen[2];

static void outpath(char *buf, size_t n, const char *name, const char *ext)
{
    snprintf(buf, n, "%s/%s%s", opt.out ? opt.out : ".", name, ext);
}

static void save_panel(const char *name)
{
    static uint8_t rgb[NPX * 3];
    char p[512];
    host_panel_rgb(rgb);
    // the screen-off timer's dim, as the glass would show it: the panel's brightness against the user's (the
    // brightness setting itself isn't applied to shots: they show the frame as drawn)
    extern int host_brightness;
    extern int fig_brightness(void);
    int full = fig_brightness() * 100 / 8;
    if (full > 0 && host_brightness < full) for (int i = 0; i < NPX * 3; i++) rgb[i] = (uint8_t)(rgb[i] * host_brightness / full);
    outpath(p, sizeof p, name, ".png");
    png_write_rgb(p, rgb, FIG_W, FIG_H);
    outpath(p, sizeof p, name, ".rgb.png");
    png_write_rgb(p, last_rgb, FIG_W, FIG_H);
    {   // the colour checks on the panel as sent (not dimmed by the screen-off timer: the frame before the dither isn't)
        static uint8_t sent[NPX * 3];
        host_panel_rgb(sent);
        colour_shot(name, sent, last_rgb);
    }
    if (opt.glass) {                              // the glass view (colour.c: uncalibrated until the profile's "glass" is measured)
        static uint8_t gl[NPX * 3];
        memcpy(gl, rgb, sizeof gl);
        colour_glass_apply(gl, NPX);
        outpath(p, sizeof p, name, ".glass.png");
        png_write_rgb(p, gl, FIG_W, FIG_H);
    }
    if (opt.leds && host_leds_shown()) {          // the panel with the LEDs round it (leds_view.c)
        int h;
        uint8_t *im = leds_image(rgb, &h);
        outpath(p, sizeof p, name, ".leds.png");
        png_write_rgb(p, im, FIG_W + (h - FIG_H), h);
        free(im);
    }
    host_shot_keep(name, rgb);
}

/// The panel (outside the glass: black) with a margin round it where the LEDs glow at their places; malloc'd,
/// (FIG_W + 2M) x *h, *h = FIG_H + 2M (M: host_leds_margin), the panel at (M, M).
static uint8_t *leds_image(const uint8_t *rgb, int *h)
{
    int m = host_leds_margin(FIG_W / 2.0f), w = FIG_W + 2 * m;
    *h = FIG_H + 2 * m;
    uint8_t *im = calloc((size_t)w * *h, 3);
    for (int y = 0; y < FIG_H; y++)
        for (int x = 0; x < FIG_W; x++)
            if (host_on_glass(x, y)) memcpy(im + ((size_t)(y + m) * w + x + m) * 3, rgb + ((size_t)y * FIG_W + x) * 3, 3);
    host_leds_paint(im, NULL, w, *h, m + FIG_W / 2.0f, m + FIG_H / 2.0f, FIG_W / 2.0f);
    return im;
}

// main.c is compiled with gfx_begin/gfx_end renamed to these: the real ones, plus the checks.
void host_gfx_begin(void)
{
    gfx_begin();
    uint8_t *fb = gfx_rgb();
    if (opt.fresh) { memset(fb, 0, NPX * 3); gfx_invalidate(); }
    if (opt.check) {
        int n = 0, x0 = FIG_W, y0 = FIG_H, x1 = -1, y1 = -1;
        for (int i = 0; i < NPX; i++)
            if (fb[i * 3] | fb[i * 3 + 1] | fb[i * 3 + 2]) {
                n++;
                int x = i % FIG_W, y = i / FIG_W;
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
        if (n) {
            chk.staleFrames++; chk.stalePx += n;
            if (chk.firstStale < 0) {
                chk.firstStale = frame + 1;
                char nm[64], p[512];
                snprintf(nm, sizeof nm, "stale-frame%04d", frame + 1);
                outpath(p, sizeof p, nm, ".png");
                png_write_rgb(p, fb, FIG_W, FIG_H);
                fprintf(stderr, "check: frame %d starts with %d px left from before (%d,%d–%d,%d): %s\n", frame + 1, n, x0, y0, x1, y1, p);
            }
        }
    }
    host_sem_frame_begin();
    { extern double host_sem_us; semUs0 = host_sem_us; }
    drawT0 = mono_us();
}

void host_gfx_end(void)
{
    extern double host_sem_us;                    // (the semantics recorder's own time, taken out: sem.c)
    double drawUs = mono_us() - drawT0 - (host_sem_us - semUs0);   // the frame's drawing, on the Mac (the cost model scales it)
    if (drawUs < 0) drawUs = 0;
    memcpy(last_rgb, gfx_rgb(), sizeof last_rgb);
    int px0 = host_panel_px;
    host_sem_frame_end();
    layoutDue = true;
    gfx_end();                                    // the sender (priority 6) runs right here and fills host_panel
    sentPx += host_panel_px - px0;
    frame++;
    frame_stats(drawUs, host_panel_px - px0);
    if (opt.hashes) fprintf(opt.hashes, "%d %.3f %08x %s\n", frame, host_now(),
                            (unsigned)esp_rom_crc32_le(0, (const uint8_t *)host_panel, sizeof(uint16_t) * NPX), host_ext_tag());
    for (int i = 0; i < opt.ndump; i++)
        if (opt.dump[i] == frame) { char nm[32]; snprintf(nm, sizeof nm, "frame%04d", frame); save_panel(nm); }
}

// A frame the OS skipped (nothing changed: gfx.h): the panel keeps the last one; it still counts as a frame.
void host_gfx_skip(void)
{
    layout_check();
    gfx_skip();
    frame++;
    frame_stats(0, 0);
    if (opt.hashes) fprintf(opt.hashes, "%d %.3f %08x %s\n", frame, host_now(),
                            (unsigned)esp_rom_crc32_le(0, (const uint8_t *)host_panel, sizeof(uint16_t) * NPX), host_ext_tag());
    for (int i = 0; i < opt.ndump; i++)
        if (opt.dump[i] == frame) { char nm[32]; snprintf(nm, sizeof nm, "frame%04d", frame); save_panel(nm); }
}

// ----- the scenario -----

void (*host_pump)(void);           // the simulator's window and control socket, served while a command waits
static void wait_s(double s)
{
    double until = host_now() + s;
    if (!host_pump) { host_sleep_until(until); return; }
    while (host_now() < until) {
        double next = host_now() + 1.0 / 60;
        host_sleep_until(next < until ? next : until);
        host_pump();
    }
}

static const char *rest_of(const char *line, int skip)
{
    const char *p = line;
    for (int i = 0; i < skip; i++) {
        while (*p == ' ' || *p == '\t') p++;
        while (*p && *p != ' ' && *p != '\t') p++;
    }
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

static int lineNo;
static int expectFails;
static char expectWhy[256];
static void expect_shot(const char *why);
static void run_line(char *line);
static void run_line_s(const char *l) { char b[256]; snprintf(b, sizeof b, "%s", l); run_line(b); }
static void host_film(const char *name, int n, int every);
static int run_finish(const char *scn);
static const char *scnName;
static void bad(const char *line)
{
    if (bad_jmp) { snprintf(bad_msg, sizeof bad_msg, "can't read: %s", line); longjmp(*bad_jmp, 1); }
    fprintf(stderr, "%s:%d: can't read: %s\n", scnName, lineNo, line);
    exit(2);
}

// ----- what an app's extension (host_ext.h) can call -----
void host_bad(const char *line) { bad(line); }
void host_wait(double s) { wait_s(s); }
void host_run_line(const char *l) { run_line_s(l); }
const char *host_rest_of(const char *line, int skip) { return rest_of(line, skip); }
int host_line_no(void) { return lineNo; }
int host_frame_no(void) { return frame; }

static void run_line(char *line)
{
    char *nl = strpbrk(line, "\r\n");
    if (nl) *nl = 0;
    char *hash = line;
    while (*hash == ' ' || *hash == '\t') hash++;
    if (!*hash || *hash == '#') return;
    char cmd[32] = "", a[64] = "", b[64] = "";
    float f[5] = { 0 };
    sscanf(hash, "%31s", cmd);
    const char *args = rest_of(hash, 1);
    if (!strcmp(cmd, "boot")) {}                  // (read before the start: cmd_run)
    else if (!strcmp(cmd, "push")) {             // push settings|system: a system screen pushed (the recovery scenarios)
        extern const fig_screen_t FIG_SCREEN_SETTINGS, FIG_SCREEN_SYSTEM;
        if (!strncmp(args, "system", 6)) fig_nav_push(&FIG_SCREEN_SYSTEM, FIG_ENTER_PUSH);
        else fig_nav_push(&FIG_SCREEN_SETTINGS, FIG_ENTER_PUSH);
    }
    else if (!strcmp(cmd, "wait")) { if (sscanf(args, "%f", &f[0]) != 1) bad(line); wait_s(f[0]); }
    else if (!strcmp(cmd, "frames")) { int n = atoi(args), until = frame + n; while (frame < until) wait_s(0.001); }
    else if (!strcmp(cmd, "shot")) { if (sscanf(args, "%63s", a) != 1) bad(line); save_panel(a); }
    else if (!strcmp(cmd, "trace")) nav_trace = !strcmp(args, "on");
    else if (!strcmp(cmd, "leds")) {             // leds on|off: shots (NAME.leds.png), the contact sheet and films show the LEDs
                                                  // round the panel (on by default on a board with LEDs)
        if (!args[0]) { /* (the socket's `leds`: host_command replies what they show) */ }
        else if (strcmp(args, "on") && strcmp(args, "off")) bad(line);
        else opt.leds = !strcmp(args, "on");
    }
    else if (!strcmp(cmd, "frame-ms")) { extern int host_frame_ms; host_frame_ms = atoi(args); }   // frame-ms N: the loop waits N ms between frames
                                                                                              // (a loop as slow as the board's; 0: back to 33 ms)
    else if (!strcmp(cmd, "battery")) {          // battery N [charging]
        extern bool host_charging;
        if (sscanf(args, "%d %63s", &host_battery, a) < 1) bad(line);
        host_charging = !strcmp(a, "charging");
        fig_comp_changed("sys.battery");          // (on the board the face reads the level every 5 s)
    }
    else if (!strcmp(cmd, "panel-check")) {      // the shadow (`console panel on`) holds exactly what reached the panel
        extern uint16_t *gfx__shadow(void); extern int gfx__burst_count(void); extern uint16_t host_panel[];
        const uint16_t *sh = gfx__shadow();
        int bad = 0, min = 0;
        if (sscanf(args, "%d", &min) != 1) min = 0;
        if (!sh) bad = -1;
        else for (int i = 0; i < FIG_W * FIG_H; i++) if ((uint16_t)((sh[i] >> 8) | (sh[i] << 8)) != host_panel[i]) bad++;
        if (bad || gfx__burst_count() < min) { fprintf(stderr, "panel-check: %d pixels differ, %d burst frames (wanted %d)\n", bad, gfx__burst_count(), min); exit(1); }
    }
    else if (!strcmp(cmd, "console")) {          // console CMD [ARGS]: a console command (the board's), e.g. an app's own
        extern void host_console(const char *cmd, const char *a);
        if (sscanf(args, "%63s", a) != 1) bad(line);
        host_console(a, rest_of(args, 1));
    }
    else if (!strcmp(cmd, "voice")) host_level = (float)atof(args);
    else if (!strcmp(cmd, "finger")) host_in.finger = !strcmp(args, "on");   // finger on|off: a fingertip, not a mouse point
    else if (!strcmp(cmd, "seed")) host_seed(strtoull(args, NULL, 10));
    else if (!strcmp(cmd, "invalidate")) gfx_invalidate();
    else if (!strcmp(cmd, "down") || !strcmp(cmd, "move")) {
        if (sscanf(args, "%f %f", &f[0], &f[1]) != 2) bad(line);
        host_in.down = true; host_in.x0 = host_in.x1 = f[0]; host_in.y0 = host_in.y1 = f[1]; host_in.t0 = host_in.t1 = host_now();
    }
    else if (!strcmp(cmd, "up")) host_in.down = false;
    else if (!strcmp(cmd, "tap") || !strcmp(cmd, "hold")) {
        int n = sscanf(args, "%f %f %f", &f[0], &f[1], &f[2]);
        if (n < 2) bad(line);
        float dur = n == 3 ? f[2] : cmd[0] == 't' ? 0.1f : 1.0f;
        host_in.down = true; host_in.x0 = host_in.x1 = f[0]; host_in.y0 = host_in.y1 = f[1]; host_in.t0 = host_in.t1 = host_now();
        wait_s(dur);
        host_in.down = false;
    }
    else if (!strcmp(cmd, "drag")) {
        if (sscanf(args, "%f %f %f %f %f", &f[0], &f[1], &f[2], &f[3], &f[4]) != 5) bad(line);
        host_in.down = true; host_in.x0 = f[0]; host_in.y0 = f[1]; host_in.x1 = f[2]; host_in.y1 = f[3];
        host_in.t0 = host_now(); host_in.t1 = host_in.t0 + f[4];
        // a mouse rests a frame at the end, then lifts; a finger (`finger on`) lifts at the end of its move, still moving
        // (a fling's release velocity, not the forced 50 ms rest)
        wait_s(f[4] + (host_in.finger ? 0 : 0.05));
        host_in.down = false;
    }
    else if (!strcmp(cmd, "button")) {
        if (sscanf(args, "%63s %63s", a, b) != 2) bad(line);
        bool *bt = !strcmp(a, "top") ? &host_in.top : !strcmp(a, "bottom") ? &host_in.bottom : NULL;
        if (!bt) bad(line);
        // down|up by hand; press (80 ms), hold (800 ms), double (two presses 120 ms apart), as the board's "in button"
        if (!strcmp(b, "down") || !strcmp(b, "up")) *bt = !strcmp(b, "down");
        else if (!strcmp(b, "press")) { *bt = true; wait_s(0.08); *bt = false; wait_s(0.02); }
        else if (!strcmp(b, "hold")) { *bt = true; wait_s(0.8); *bt = false; wait_s(0.02); }
        else if (!strcmp(b, "double")) { *bt = true; wait_s(0.08); *bt = false; wait_s(0.12); *bt = true; wait_s(0.08); *bt = false; wait_s(0.02); }
        else bad(line);
    }
    else if (!strcmp(cmd, "knob")) {           // knob +N|-N [S] (N detents, spread over S seconds: 0.03 s each) | press | hold [S] | down | up
        if (sscanf(args, "%63s %63s", a, b) < 1) bad(line);
        if (a[0] == '+' || a[0] == '-' || (a[0] >= '0' && a[0] <= '9')) {
            int n = atoi(a), k = n < 0 ? -n : n;
            float each = b[0] ? (float)atof(b) / (k ? k : 1) : 0.03f;
            for (int i = 0; i < k; i++) { host_in.knob += n < 0 ? -1 : 1; host_in.knob_turns++; wait_s(each); }
        }
        else if (!strcmp(a, "press")) { host_in.knob_down = true; wait_s(0.08); host_in.knob_down = false; wait_s(0.02); }
        else if (!strcmp(a, "hold")) { host_in.knob_down = true; wait_s(b[0] ? atof(b) : 0.8); host_in.knob_down = false; wait_s(0.02); }
        else if (!strcmp(a, "down") || !strcmp(a, "up")) host_in.knob_down = a[0] == 'd';
        else bad(line);
    }
    else if (!strcmp(cmd, "tilt")) { float g = (float)atof(args); host_in.ax = 0; host_in.ay = g; host_in.az = sqrtf(fmaxf(0, 1 - g * g)); }
    else if (!strcmp(cmd, "accel")) { if (sscanf(args, "%f %f %f", &f[0], &f[1], &f[2]) != 3) bad(line); host_in.ax = f[0]; host_in.ay = f[1]; host_in.az = f[2]; }
    else if (!strcmp(cmd, "shake")) {
        float ax = host_in.ax, ay = host_in.ay, az = host_in.az;
        host_in.ax += 2; wait_s(0.07); host_in.ax = ax - 2; wait_s(0.07); host_in.ax = ax; host_in.ay = ay; host_in.az = az;
    }
    else if (!strcmp(cmd, "log")) fprintf(stderr, "[%8.3f frame %d] %s\n", host_now(), frame, args);
    else if (!strcmp(cmd, "alloc")) {            // alloc fail internal|psram|any N: the next N allocations from that pool fail
        extern void host_alloc_fail(int pool, int n);
        char what[16] = "", pool[16] = ""; int k = 1;
        if (sscanf(args, "%15s %15s %d", what, pool, &k) < 2 || strcmp(what, "fail")) bad(line);
        host_alloc_fail(!strcmp(pool, "internal") ? 0 : !strcmp(pool, "psram") ? 1 : -1, k);
    }
    else if (!strcmp(cmd, "expect")) {           // expect WHAT ARGS: what the screen must be now, else the run fails (a labelled shot)
        char what[32] = "";
        sscanf(args, "%31s", what);
        const char *v = rest_of(args, 1);
        char got[200] = "";
        bool ok = true;
        const fig_app_t *fg = fig_app_foreground();
        const char *top = fig_nav_depth() ? fig_nav_top()->name : "?";
        if (!strcmp(what, "screen")) { ok = !strcmp(top, v); snprintf(got, sizeof got, "the screen is \"%s\"", top); }
        else if (!strcmp(what, "app")) { const char *id = fg ? fg->id : "system"; ok = !strcmp(id, v); snprintf(got, sizeof got, "the app in front is %s", id); }
        else if (!strcmp(what, "dialog")) { ok = fig_dialog_any(); snprintf(got, sizeof got, "no dialog is up"); }
        else if (!strcmp(what, "no-dialog")) { ok = !fig_dialog_any(); snprintf(got, sizeof got, "a dialog is up"); }
        else if (!strcmp(what, "still")) { ok = !fig_nav_moving(); snprintf(got, sizeof got, "a transition is running"); }
        else if (!strcmp(what, "setting")) {      // expect setting KEY VALUE: a system setting's value now
            char key[40] = "", want[100] = "", have[100] = "(not set)";
            if (sscanf(v, "%39s %99[^\n]", key, want) < 1) bad(line);
            if (!settings_get(key, have, sizeof have)) strcpy(have, "(not set)");
            ok = !strcmp(have, want); snprintf(got, sizeof got, "%s is %s", key, have);
        }
        else if (!strcmp(what, "vibrations")) {
            int want;
            if (sscanf(v, "%d", &want) != 1) bad(line);
            ok = host_vibrations == want;
            snprintf(got, sizeof got, "%d vibration pulses", host_vibrations);
        }
        else if (!strcmp(what, "leds")) {        // expect leds lit N | leds dark: how many of the board's LEDs are lit now
            int lit = host_leds_lit(), want = 0;
            if (!strncmp(v, "dark", 4)) want = 0;
            else if (sscanf(v, "lit %d", &want) != 1) bad(line);
            ok = lit == want;
            size_t o = (size_t)snprintf(got, sizeof got, "%d of %d lit:", lit, host_led_n);
            for (int i = 0; i < host_led_n && i < 16 && o < sizeof got - 12; i++)
                o += (size_t)snprintf(got + o, sizeof got - o, " %02X%02X%02X", host_leds[3 * i], host_leds[3 * i + 1], host_leds[3 * i + 2]);
        }
        else if (!strcmp(what, "text") || !strcmp(what, "no-text") || !strcmp(what, "target")) {
            sem_kind_t k = what[0] == 't' && what[1] == 'a' ? SEM_TARGET : SEM_TEXT;
            bool found = false;
            for (int i = 0; i < host_sem_count(); i++) {
                const sem_node_t *n = host_sem_at(i);
                if (n->kind == k && n->a > 0.1f && strstr(n->label, v)) { found = true; break; }
            }
            ok = what[0] == 'n' ? !found : found;
            // what is there instead: the texts (or targets) on the screen now
            size_t o = (size_t)snprintf(got, sizeof got, "%s; on the screen:", found ? "it is there" : "it isn't there");
            for (int i = 0; i < host_sem_count() && o < sizeof got - 24; i++) {
                const sem_node_t *n = host_sem_at(i);
                if (n->kind == k && n->a > 0.1f && n->label[0]) o += (size_t)snprintf(got + o, sizeof got - o, " \"%.20s\"", n->label);
            }
        } else bad(line);
        if (!ok) {
            expectFails++;
            snprintf(expectWhy, sizeof expectWhy, "%s:%d: expect %s %s: %s", scnName ? scnName : "sim", lineNo, what, v, got);
            fprintf(stderr, "FAIL %s\n", expectWhy);
            expect_shot(expectWhy);
            if (bad_jmp) { snprintf(bad_msg, sizeof bad_msg, "expect %s %s: %s", what, v, got); longjmp(*bad_jmp, 1); }
        }
    }
    // ----- the device commands (the same words as figos dev on the board): open, home, press, swipe, film, record -----
    else if (!strcmp(cmd, "open")) {             // open APP_ID: the app's first screen, from the face, at once
        const fig_app_t *app = NULL;
        for (int i = 0; i < fig_app_count(); i++) if (!strcmp(fig_app_at(i)->id, args)) app = fig_app_at(i);
        if (!app || !app->on_open) bad(line);
        fig_dialogs_close_now();
        fig_nav_jump(NULL); fig__home_reset();
        if (appOpenedAt < 0) { appOpenedAt = frame; heapAtOpen[0] = host_heap_live(false); heapAtOpen[1] = host_heap_live(true); host_heap_peak_reset(); }
        app->on_open();
    }
    else if (!strcmp(cmd, "home")) { fig_dialogs_close_now(); fig_nav_jump(NULL); fig__home_reset(); }
    else if (!strcmp(cmd, "tour")) { fig_dialogs_close_now(); fig_nav_jump(NULL); fig__home_reset(); fig_tour_start(); }
    else if (!strcmp(cmd, "notify")) {           // notify APP_ID TITLE|TEXT: a notification from that app (no tap action: its on_open)
        char id[32] = "", rest[200] = "";
        if (sscanf(args, "%31s %199[^\n]", id, rest) < 1) bad(line);
        const fig_app_t *app = NULL;
        for (int i = 0; i < fig_app_count(); i++) if (!strcmp(fig_app_at(i)->id, id)) app = fig_app_at(i);
        if (!app) bad(line);
        char *bar = strchr(rest, '|');
        if (bar) *bar++ = 0;
        fig_notify(app, rest, bar ? bar : "", NULL, NULL);
    }
    else if (!strcmp(cmd, "press")) {            // press top|bottom: a short click (top: the app's, else home; bottom: lock)
        if (sscanf(args, "%63s", a) != 1 || (strcmp(a, "top") && strcmp(a, "bottom"))) bad(line);
        bool *bt = a[0] == 't' ? &host_in.top : &host_in.bottom;
        *bt = true; wait_s(0.05); *bt = false; wait_s(0.02);
    }
    else if (!strcmp(cmd, "swipe")) {            // swipe up|down|left|right|back: a finger across the middle (back: from the left edge)
        static const struct { const char *d; float x0, y0, x1, y1; } S[] = {
            { "up", 233, 380, 233, 100 }, { "down", 233, 100, 233, 380 }, { "left", 380, 233, 100, 233 },
            { "right", 100, 233, 380, 233 }, { "back", 12, 233, 400, 233 } };
        // a finger's back swipe starts where a fingertip's centroid first reports at the left edge: 22 px in (inside the
        // 32 px band; a mouse point at x 12 is a place a fingertip may never report)
        int k = -1;
        for (int i = 0; i < 5; i++) if (!strcmp(args, S[i].d)) k = i;
        if (k < 0) bad(line);
        char l2[96];
        snprintf(l2, sizeof l2, "drag %g %g %g %g 0.25", k == 4 && host_in.finger ? 22.0f : S[k].x0, S[k].y0, S[k].x1, S[k].y1);
        run_line_s(l2);
    }
    else if (!strcmp(cmd, "film")) {             // film NAME N [EVERY]: the next N frames (every EVERYth) on one strip
        int n = 0, every = 1;
        if (sscanf(args, "%63s %d %d", a, &n, &every) < 2 || n < 1 || n > 48) bad(line);
        host_film(a, n, every < 1 ? 1 : every);
    }
    else if (!strcmp(cmd, "record")) {           // record DIR | record stop: every frame as DIR/f00001.png …
        static char dir[512];
        if (!strcmp(args, "stop")) opt.record = NULL;
        else { snprintf(dir, sizeof dir, "%s", args); mkdir(dir, 0755); opt.record = dir; opt.recorded = 0; }
    }
    else if (!strcmp(cmd, "face")) { extern void fig__face_command(const char *); fig__face_command(args); }   // face md|bd|co|cd|picker|edit|leave|app ID|off
    else if (!strcmp(cmd, "set")) {              // set KEY VALUE: a setting (VALUE - : empty)
        if (sscanf(args, "%63s %63s", a, b) < 1) bad(line);
        char *sl = strchr(a, '/');                   // APP/KEY: that app's setting
        if (sl) { extern void fig__settings_ns(const char *, char *); char ns[16]; *sl = 0; fig__settings_ns(a, ns); settings_set_in(ns, sl + 1, strcmp(b, "-") ? b : ""); }
        else settings_set(a, strcmp(b, "-") ? b : "");
        if (!strncmp(a, "fc.", 3)) { extern void fig__face_reload(void); fig__face_reload(); }
    }
    else if (!strcmp(cmd, "text")) {             // text tap|hold WORD|AT [S], text handle|grab caret|start|end DX DY [S]: the text view's
        char w0[16] = "", w1[64] = "";             // points as fingers (textview.h); WORD: its first occurrence's middle
        float d[3] = { 0, 0, 0 };
        int n = sscanf(args, "%15s %63s %f %f %f", w0, w1, &d[0], &d[1], &d[2]);
        fig_textview_t *tv = fig__textview_focus();
        float x = 0, y = 0;
        if (n < 2 || !tv) bad(line);
        if (!strcmp(w0, "grab")) {                // text grab caret|start|end DX DY: the finger on the handle, moved, left down
            if (n < 4 || !fig_textview_handle_point(tv, w1, &x, &y)) bad(line);
            char l2[96];
            snprintf(l2, sizeof l2, "down %.0f %.0f", x, y); run_line_s(l2);
            wait_s(0.05);
            for (int k = 1; k <= 12; k++) { snprintf(l2, sizeof l2, "move %.1f %.1f", x + d[0] * k / 12, y + d[1] * k / 12); run_line_s(l2); wait_s(1.0 / 30); }
        } else if (!strcmp(w0, "handle")) {
            if (n < 4 || !fig_textview_handle_point(tv, w1, &x, &y)) bad(line);
            char l2[128];
            snprintf(l2, sizeof l2, "drag %.0f %.0f %.0f %.0f %.2f", x, y, x + d[0], y + d[1], n >= 5 ? d[2] : 0.5f);
            run_line_s(l2);
        } else if (!strcmp(w0, "tap") || !strcmp(w0, "hold")) {
            if (!fig_textview_point(tv, w1, &x, &y)) bad(line);
            char l2[96];
            if (n >= 3) snprintf(l2, sizeof l2, "%s %.0f %.0f %.2f", w0, x, y, d[0]);
            else snprintf(l2, sizeof l2, "%s %.0f %.0f", w0, x, y);
            run_line_s(l2);
        } else if (!strcmp(w0, "where")) {
            if (!fig_textview_point(tv, w1, &x, &y)) bad(line);
            fprintf(stderr, "text %s: %.0f %.0f\n", w1, x, y);
        } else bad(line);
    }
    else if (!strcmp(cmd, "link")) { extern void fig__link_fake(const char *); fig__link_fake(args); }   // figOS Link's network (link_fake.c)
    else if (!host_ext_command(cmd, args, line)) bad(line);   // an app's own words (host_ext.h), else unreadable
}

static void main_task(void *arg) { (void)arg; app_main(); }


const char *host_scenario_path(void) { return scnName; }

static int cmd_run(const char *scn)
{
    FILE *f = fopen(scn, "r");
    if (!f) { perror(scn); return 2; }
    scnName = scn;
    {   // `boot …` lines (anywhere; read before the firmware starts): how the last boot ended, for the recovery screens
        extern int host_boot_reason, host_boot_streak, host_boot_safe, host_boot_reset, host_boot_blame_n;
        extern char host_boot_blame[24];
        char l[256], w[32], a[32]; int c3;
        while (fgets(l, sizeof l, f)) {
            if (strncmp(l, "boot ", 5)) continue;
            a[0] = 0; c3 = 1;
            if (sscanf(l + 5, "%31s %31s %d", w, a, &c3) < 1) continue;
            if (!strcmp(w, "crash")) { host_boot_reason = 1; snprintf(host_boot_blame, sizeof host_boot_blame, "%s", a); host_boot_blame_n = c3; }   // crash APP [N in a row]
            else if (!strcmp(w, "streak")) host_boot_streak = atoi(a);
            else if (!strcmp(w, "safe")) host_boot_safe = 1;
            else if (!strcmp(w, "reset")) host_boot_reset = !strcmp(a, "network") ? 1 : !strcmp(a, "appdata") ? 2 : 3;
        }
        rewind(f);
    }
    host_task_start(main_task, "main", 1, NULL);    // app_main: the board set up, the first frame drawn, then it waits
    char line[1024];
    while (fgets(line, sizeof line, f)) { lineNo++; run_line(line); }
    fclose(f);
    { extern void host_heap_pools_off(void); host_heap_pools_off(); }   // (the sheets and films after it are the harness's)
    extern int host_stack_report(FILE *f, bool print);
    int stacks = host_stack_report(stdout, false);      // tasks that used more stack than they asked for (× the scale)
    bool bad = chk.staleFrames || host_errors || stacks || layoutFails || colourFails;
    printf("%s: %d frames, %.2f s, %.0f px sent a frame on average%s", scn, frame, host_now(), frame ? (double)sentPx / frame : 0.0,
           opt.check ? "" : "\n");
#ifdef _WIN32
    // (Windows: no guard pages or deepest-use count for task stacks, tools/host/src/rtos.c; macOS and Linux check them)
    if (opt.check)
        printf("; check: %s (frames starting with leftovers %d, firmware errors %d, task stacks not checked on Windows)\n", bad ? "FAIL" : "ok",
               chk.staleFrames, host_errors);
#else
    if (opt.check)
        printf("; check: %s (frames starting with leftovers %d, firmware errors %d, tasks over their stack %d)\n", bad ? "FAIL" : "ok",
               chk.staleFrames, host_errors, stacks);
#endif
    if (stacks || host_verbose) host_stack_report(stdout, true);
    if (opt.check) printf("layout: %s (%d screens at rest checked; %d problems%s)\n", layoutFails ? "FAIL" : "ok", layoutChecked,
                          layoutFails, layoutAllowed ? ", more allowed by --allow" : "");
    if (opt.check) printf("colour: %s (%d problems%s)\n", colourFails ? "FAIL" : "ok", colourFails, colourAllowed ? ", more allowed by --allow" : "");
    host_ext_report();
    if (host_sfx_total) printf("  sounds: %s\n", host_sfx_log);
    int broken = run_finish(scn);
    if (expectFails) printf("expect: FAIL, %d failed (the first: %s)\n", expectFails, expectWhy);
    return (opt.check && bad) || ((opt.budget || opt.os_budget) && broken) || expectFails ? 1 : 0;
}

// ----- the contact sheet -----

static stbtt_fontinfo sheetFont;

static void sheet_font(void);
void host_sheet_text(uint8_t *img, int W, int H, float x, float y, float px, const char *s, uint32_t col)
{
    sheet_font();
    float sc = stbtt_ScaleForPixelHeight(&sheetFont, px);
    int asc; stbtt_GetFontVMetrics(&sheetFont, &asc, NULL, NULL);
    float pen = x;
    int base = (int)(y + asc * sc);
    uint32_t prev = 0;
    for (const uint8_t *p = (const uint8_t *)s; *p;) {
        uint32_t cp = *p++;                                     // UTF-8 (the labels use ·, − and …)
        if (cp >= 0xE0 && p[0] && p[1]) { cp = (cp & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63); p += 2; }
        else if (cp >= 0xC0 && p[0]) { cp = (cp & 31) << 6 | (p[0] & 63); p += 1; }
        if (prev) pen += stbtt_GetCodepointKernAdvance(&sheetFont, prev, cp) * sc;
        int adv, lsb, x0, y0, x1, y1;
        stbtt_GetCodepointHMetrics(&sheetFont, cp, &adv, &lsb);
        stbtt_GetCodepointBitmapBox(&sheetFont, cp, sc, sc, &x0, &y0, &x1, &y1);
        int w = x1 - x0, h = y1 - y0;
        if (w > 0 && h > 0) {
            uint8_t *bm = calloc(w * h, 1);
            stbtt_MakeCodepointBitmap(&sheetFont, bm, w, h, w, sc, sc, cp);
            for (int j = 0; j < h; j++)
                for (int i = 0; i < w; i++) {
                    int X = (int)pen + x0 + i, Y = base + y0 + j;
                    if (X < 0 || Y < 0 || X >= W || Y >= H) continue;
                    float a = bm[j * w + i] / 255.0f;
                    uint8_t *q = img + ((size_t)Y * W + X) * 3;
                    for (int k = 0; k < 3; k++) q[k] = (uint8_t)(q[k] * (1 - a) + ((col >> (16 - 8 * k)) & 255) * a + 0.5f);
                }
            free(bm);
        }
        pen += adv * sc;
        prev = cp;
    }
}

#define COLS 6
#define PAD 18
#define LABH 34
#define HEAD 70
#define MAXCELLS 48
static void main_task(void *arg);
void host_start_main(void) { host_task_start(main_task, "main", 1, NULL); }


/// figos-host sheet: an extension's contact sheet (host_ext.h); 3 when no extension makes one.
static int cmd_sheet(const char *path)
{
    int r = host_ext_sheet(path);
    if (r < 0) { printf("sheet: no app in this build makes a contact sheet\n"); return 3; }
    return r;
}

// ----- the device profile and the cost model -----
//
// A profile (tools/figos/profiles/*.json) says what the device is: its panel (size, shape), what a pixel costs to
// send, what the Mac's drawing time is worth on its CPU, and its budgets. The estimate for a frame on the device:
//   send  = pixels sent × send_ns_per_px        (the panel link and the RGB565 conversion: measured on the board)
//   draw  = the Mac's drawing time × draw_scale  (the CPU and PSRAM: calibrated against board measurements)
//   frame = max(send, draw) + overhead_ms        (the sender runs on the other core, double-buffered)
// A frame is slow when frame > frame_budget_ms. The numbers are the profile's; the defaults are this board's.

static struct {
    char name[64], shape[16];
    int w, h;
    double corner, send_ns, draw_scale, overhead_ms, budget_ms, stall_ms, slow_share, alpha_share, idle_px_s;
    int alpha_frames;
    double internal_kb, psram_kb;
    double internal_free_kb, psram_free_kb, dma_largest_kb;   // the board's free memory at the end of boot (a large app loaded, Wi-Fi up)
    bool calibrated;
    double px_per_dp;              // the display's density: "px_per_dp", or 1 / "dp_per_px"
    double glyph_ms;               // a glyph rasterised on the board (performance.md: ~0.3 ms)
    double glass_mm;               // the glass's diameter (the panel's width shows across it)
    double refresh_ms, motion_fps; // the panel's refresh period (0: no refresh edges, a loop capped at 30 fps); a motion's least fps
#if FIG_W == 240
} prof = { "crowpanel-1.28", "round", 240, 240, 0, 200, 210, 0.5, 33.3, 100, 0.10, 0.5, 96000, 15, 16, 2048, 30, 4270, 28, false, 1.25, 0.3, 31.4, 0, 25 };   // (make SIZE=240)
#else
} prof = { "waveshare-amoled-1.75c", "round", 466, 466, 0, 117, 210, 0.5, 33.3, 100, 0.10, 0.5, 360000, 15, 16, 2048, 30, 4270, 28, false, 2, 0.3, 44.5, 16.825, 25 };
#endif

static const char *jfind(const char *js, const char *key)
{
    char k[80];
    snprintf(k, sizeof k, "\"%s\"", key);
    const char *p = strstr(js, k);
    if (!p) return NULL;
    p = strchr(p + strlen(k), ':');
    if (!p) return NULL;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    return p;
}
static void jnum(const char *js, const char *key, double *out) { const char *p = jfind(js, key); if (p && (*p == '-' || (*p >= '0' && *p <= '9'))) *out = atof(p); }
static void jint(const char *js, const char *key, int *out) { double d = *out; jnum(js, key, &d); *out = (int)d; }
static void jstr(const char *js, const char *key, char *out, size_t n)
{
    const char *p = jfind(js, key);
    if (!p || *p != '"') return;
    const char *e = strchr(p + 1, '"');
    if (e) snprintf(out, n, "%.*s", (int)(e - p - 1), p + 1);
}
static void jbool(const char *js, const char *key, bool *out) { const char *p = jfind(js, key); if (p) *out = !strncmp(p, "true", 4); }

/// Reads a profile; false (and why on stderr) when this build of figOS can't be that device yet.
static bool profile_load(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return false; }
    static char js[16384];
    size_t n = fread(js, 1, sizeof js - 1, f);
    js[n] = 0;
    fclose(f);
    jstr(js, "id", prof.name, sizeof prof.name);
    host_stopwatch = !strcmp(prof.name, "m5stack-stopwatch");
    jint(js, "width", &prof.w); jint(js, "height", &prof.h);
    jstr(js, "shape", prof.shape, sizeof prof.shape);
    jnum(js, "corner_px", &prof.corner);
    jnum(js, "send_ns_per_px", &prof.send_ns);
    jnum(js, "draw_scale", &prof.draw_scale);
    jnum(js, "overhead_ms", &prof.overhead_ms);
    { bool te = true; jbool(js, "te", &te); if (!te) prof.refresh_ms = 0; }    // (display.te false: no refresh edges)
    jnum(js, "refresh_ms", &prof.refresh_ms);
    jnum(js, "glyph_ms", &prof.glyph_ms);
    jnum(js, "glass_mm", &prof.glass_mm);
    jnum(js, "motion_fps", &prof.motion_fps);
    {   // the glass view's transform (colour.c): "glass": { "measured", "gamma", "black", "matrix": [9], "curve_r|g|b": [33] }
        const char *g = jfind(js, "glass");
        if (g && *g == '{') {
            double v;
            jbool(g, "measured", &colour_glass.measured);
            v = colour_glass.gamma; jnum(g, "gamma", &v); colour_glass.gamma = (float)v;
            v = colour_glass.black; jnum(g, "black", &v); colour_glass.black = (float)v;
            const char *m = jfind(g, "matrix");
            if (m && *m == '[') { m++; for (int i = 0; i < 9; i++) { colour_glass.matrix[i] = (float)strtod(m, (char **)&m); while (*m == ',' || *m == ' ' || *m == '\n') m++; } }
            static const char *cn[3] = { "curve_r", "curve_g", "curve_b" };
            for (int c = 0; c < 3; c++) {
                const char *q = jfind(g, cn[c]);
                if (!q || *q != '[') continue;
                q++;
                for (int i = 0; i < 33; i++) { colour_glass.curve[c][i] = (float)strtod(q, (char **)&q); while (*q == ',' || *q == ' ' || *q == '\n') q++; }
                colour_glass.has_curve = true;
            }
        }
    }
    jnum(js, "frame_budget_ms", &prof.budget_ms);
    jnum(js, "stall_ms", &prof.stall_ms);
    jnum(js, "slow_share", &prof.slow_share);
    jnum(js, "alpha_screen_share", &prof.alpha_share);
    jnum(js, "idle_px_per_s", &prof.idle_px_s);
    jint(js, "alpha_frames", &prof.alpha_frames);
    jnum(js, "app_internal_heap_kb", &prof.internal_kb);
    jnum(js, "app_psram_heap_kb", &prof.psram_kb);
    jnum(js, "internal_free_kb", &prof.internal_free_kb);
    jnum(js, "psram_free_kb", &prof.psram_free_kb);
    jnum(js, "dma_largest_kb", &prof.dma_largest_kb);
    jbool(js, "calibrated", &prof.calibrated);
    { double d = 0; jnum(js, "dp_per_px", &d); if (d > 0) prof.px_per_dp = 1 / d; jnum(js, "px_per_dp", &prof.px_per_dp); }
    {   // what the device has ("caps": ["touch", "knob", "leds", …]; a profile without it: the 466 board's parts) and
        // its LEDs ("leds": { "count": N })
        const char *c = jfind(js, "caps");
        if (c && *c == '[') {
            const char *e = strchr(c, ']');
            char list[256];
            snprintf(list, sizeof list, "%.*s", e ? (int)(e - c) : 0, c);
            static const struct { const char *w; uint32_t bit; } CAPS[] = {
                { "\"touch\"", BOARD_CAP_TOUCH }, { "\"top\"", BOARD_CAP_TOP }, { "\"bottom\"", BOARD_CAP_BOTTOM },
                { "\"knob\"", BOARD_CAP_KNOB }, { "\"imu\"", BOARD_CAP_IMU }, { "\"speaker\"", BOARD_CAP_SPEAKER },
                { "\"mic\"", BOARD_CAP_MIC }, { "\"battery\"", BOARD_CAP_BATTERY }, { "\"power_off\"", BOARD_CAP_POWER_OFF },
                { "\"leds\"", BOARD_CAP_LEDS }, { "\"te\"", BOARD_CAP_TE }, { "\"emissive\"", BOARD_CAP_EMISSIVE },
                { "\"rtc\"", BOARD_CAP_RTC }, { "\"vibration\"", BOARD_CAP_VIBRATION } };
            host_caps = 0;
            for (int i = 0; i < (int)(sizeof CAPS / sizeof CAPS[0]); i++) if (strstr(list, CAPS[i].w)) host_caps |= CAPS[i].bit;
        }
        const char *l = jfind(js, "leds");
        if (l && *l == '{') { int k = 0; jint(l, "count", &k); host_led_n = k < 0 ? 0 : k > 16 ? 16 : k; }
    }
    if (prof.w != FIG_W || prof.h != FIG_H) {
        fprintf(stderr, "profile %s is %d × %d; this build of figOS draws %d × %d (FIG_W/FIG_H are fixed at build time: "
                        "make SIZE=%d builds that size, and bin/figos picks it from the profile; design/os/multi-size.md)\n",
                prof.name, prof.w, prof.h, FIG_W, FIG_H, prof.w);
        return false;
    }
    return true;
}

static bool on_glass(int x, int y)
{
    float dx = x + 0.5f - prof.w / 2.0f, dy = y + 0.5f - prof.h / 2.0f;
    if (!strcmp(prof.shape, "round")) return dx * dx + dy * dy <= (prof.w / 2.0f) * (prof.w / 2.0f);
    if (!strcmp(prof.shape, "rrect") && prof.corner > 0) {
        float r = (float)prof.corner, ax = fabsf(dx) - (prof.w / 2.0f - r), ay = fabsf(dy) - (prof.h / 2.0f - r);
        return ax <= 0 || ay <= 0 || ax * ax + ay * ay <= r * r;
    }
    return true;
}

// ----- accepted problems (--allow FILE) -----
//
// A line "check | screen | label  # why": the check's name exactly (or *), the screen's name and the label as
// substrings (or *). A problem a line matches is printed as allowed, with the why, and doesn't fail the run: for what a
// check finds that is a design call, not a mistake. An app keeps its own in apps/NAME/allow.txt (bin/figos passes it);
// figOS's own scenarios use tools/host/allow.txt.
//
// The budgets (smooth, no stalls, idle) take a line only when it names the check and the screen exactly ("smooth |
// timer | *  # why"). A line with * or nothing for the screen, or * for the check, never excuses a budget, so one line
// can't waive every screen an app has or will have. A budget line excuses only its screen's frames, and the run prints
// how many it excused.
static bool is_budget(const char *check) { return !strcmp(check, "smooth") || !strcmp(check, "no stalls") || !strcmp(check, "idle"); }
/// The line that matches, as its file's index × 10000 + its line number, or −1; why gets its reason.
static int allow_find(const char *check, const char *screen, const char *label, char *why, size_t n)
{
    const char *f[3] = { check, screen ? screen : "", label ? label : "" };
    bool budget = is_budget(check);
    for (int i = 0; i < opt.nallow; i++) {
        FILE *fp = fopen(opt.allow[i], "r");
        if (!fp) continue;
        char line[400];
        int ln = 0;
        while (fgets(line, sizeof line, fp)) {
            ln++;
            if (line[0] == '#' || line[0] == '\n') continue;
            char *hash = strchr(line, '#'), w[3][160] = { "", "", "" }, because[200] = "";
            if (hash) { *hash = 0; snprintf(because, sizeof because, "%s", hash + 1); char *nl = strchr(because, '\n'); if (nl) *nl = 0; }
            int got = 0;
            for (char *t = strtok(line, "|"); t && got < 3; t = strtok(NULL, "|")) {
                while (*t == ' ') t++;
                char *e = t + strlen(t);
                while (e > t && (e[-1] == ' ' || e[-1] == '\n')) *--e = 0;
                snprintf(w[got++], sizeof w[0], "%s", t);
            }
            if (got < 3) continue;
            bool ok = true;
            char *at = strchr(w[0], '@');                 // check@SIZE: only at that panel size (small-target@240)
            if (at) { *at = 0; if (atoi(at + 1) != FIG_W) continue; }
            if (budget) {                                 // a budget: the check and the screen by name
                if (strcmp(w[0], check) || !strcmp(w[1], "*") || !w[1][0]) continue;
                ok = !strcmp(w[1], f[1]) && (!strcmp(w[2], "*") || strstr(f[2], w[2]) != NULL);
            } else
                for (int j = 0; j < 3 && ok; j++) ok = !strcmp(w[j], "*") || (j == 0 ? !strcmp(f[j], w[j]) : strstr(f[j], w[j]) != NULL);
            if (ok) { snprintf(why, n, "%s", because[0] == ' ' ? because + 1 : because); fclose(fp); return i * 10000 + ln; }
        }
        fclose(fp);
    }
    return -1;
}
static bool allow_match(const char *check, const char *screen, const char *label, char *why, size_t n)
{
    return allow_find(check, screen, label, why, n) >= 0;
}

// ----- per-frame numbers -----

typedef struct {
    float t, draw_us, send_ms, draw_ms, est_ms, area, alpha;   // area, alpha: shares of the panel the app painted
    int px, fb;
    const char *screen;
    const char *what;              // the OS's motion this frame: a transition ("push", "open" …), "dialog", "blind"; "" none
    bool moving;
    bool rest;                     // at rest: no finger, no button, no transition or dialog for a second, not a moving part's frame
    int glyphs;                    // glyphs rasterised in it
    int k;                         // refresh periods until the next frame starts, as the board's pacing would choose (os.c pace)
    float shown_ms;                // how long this frame stays on the glass: k × the refresh period (late: the next edge after it)
} fstat_t;
static fstat_t *fs;
static int nfs, capfs;
static struct { char name[64]; int n, every, got, skip; uint8_t *img[48]; char label[48][32]; int h[48]; bool leds; } film;

// The board's frame pacing (os.c pace), run on the cost model's estimate: a frame starts on every k-th refresh edge, k
// the fewest periods that hold its work (the estimate + 1.5 ms); k rises after two frames in a row need more, falls after
// three that would fit one fewer, never rises on the first frame of a motion, starts again at 2 after six skipped frames;
// at most 3. A frame later than k periods waits for the next edge after it. Without refresh edges (refresh_ms 0) the
// loop is capped at 30 fps. So the cost model says how long each frame is on the glass, in whole refresh periods.
static void model_frame(fstat_t *s)
{
    static int pk = 2, over, fit, rest;
    double P = prof.refresh_ms;
    bool skipped = s->px == 0 && s->draw_us == 0;
    if (P <= 0) { s->k = 1; s->shown_ms = skipped ? 33.3f : fmaxf(33.3f, s->est_ms); return; }
    if (skipped) { s->k = 1; s->shown_ms = (float)P; if (++rest == 6) { pk = 2; over = fit = 0; } return; }
    bool first = rest > 0;
    rest = 0;
    int need = (int)ceil((s->est_ms + 1.5) / P);
    int k = need < 1 ? 1 : need > 3 ? 3 : need;
    if (first) { }
    else if (k > pk) { fit = 0; if (++over >= 2) { pk = k; over = 0; } }
    else if (k < pk) { over = 0; if (++fit >= 3) { pk--; fit = 0; } }
    else over = fit = 0;
    s->k = need > pk ? need : pk;                      // late: the next edge after its work
    s->shown_ms = (float)(s->k * P);
}

static void frame_stats(double drawUs, int px)
{
    if (!nfs) { extern void host_heap_pools(double, double, double); host_heap_pools(prof.internal_free_kb, prof.psram_free_kb, prof.dma_largest_kb); }
    if (nfs == capfs) { capfs = capfs ? capfs * 2 : 1024; fs = realloc(fs, sizeof *fs * capfs); }
    fstat_t *s = &fs[nfs++];
    double screen = (double)FIG_W * FIG_H;
    s->t = (float)host_now();
    s->draw_us = (float)drawUs;
    s->px = px;
    s->send_ms = (float)(px * prof.send_ns / 1e6);
    // a glyph rasterised (text.c, the first time a size and a letter are drawn) at the board's own cost, ~0.3 ms
    // (performance.md): the Mac's rasterising is left out of drawUs, its ratio to the board's being unlike drawing's
    { extern volatile int text_raster_n; static int was; int g = text_raster_n - was; was = text_raster_n; s->glyphs = g > 0 ? g : 0; }
    s->draw_ms = (float)(drawUs * prof.draw_scale / 1000 + s->glyphs * prof.glyph_ms);
    s->est_ms = (float)((s->send_ms > s->draw_ms ? s->send_ms : s->draw_ms) + prof.overhead_ms);
    if (!px && !drawUs) s->est_ms = 0;                 // (a skipped frame: nothing drawn or sent)
    model_frame(s);
    s->area = (float)(probe_area / screen);
    s->alpha = (float)(probe_alpha_area / screen);
    s->fb = probe_framebuffer_calls;
    probe_area = probe_alpha_area = 0; probe_framebuffer_calls = 0;
    s->screen = fig_nav_depth() ? fig_nav_top()->name : "?";
    s->moving = fig_nav_moving() || fig_dialog_any();
    {   extern const char *fig__nav_transition(void); extern bool fig_menu_up(void);
        const char *tr = fig__nav_transition();
        extern bool fig_notify_showing(void);
        const fig_screen_t *top = fig_nav_depth() ? fig_nav_top() : NULL;
        s->what = tr[0] ? tr : fig_dialog_any() ? "dialog" : fig_menu_up() ? "blind" : fig_notify_showing() ? "notification"
                : top && !top->app ? "system screen" : ""; }
    if (getenv("FIGOS_HOST_FRAME_LOG")) fprintf(stderr, "F %d t %.3f us %.0f gl %d px %d est %.1f k %d shown %.1f scr %s what %s\n", frame, s->t, drawUs, s->glyphs, px, s->est_ms, s->k, s->shown_ms, s->screen, s->what);
    if (opt.frames) fprintf(opt.frames, "%d %.3f %.1f %d %d %s\n", frame, s->t, drawUs, px, s->moving, s->screen);
    {   // at rest (the idle budget): a second since the last input, transition or dialog; a frame that redrew only the
        // screen's declared moving part (.draw_moving: a ball, a slider's edge) is motion, not rest
        static double busyAt;
        static int retainedWas;
        extern int fig__retained_frames;
        int rd = fig__retained_frames - retainedWas;
        if (rd < 0) rd = fig__retained_frames;             // (the frame log zeroes it every 5 s)
        retainedWas = fig__retained_frames;
        extern bool fig_locked(void);
        static float ax, ay, az;                           // the accelerometer moved: input too (a tilt, a shake)
        bool tilt = host_in.ax != ax || host_in.ay != ay || host_in.az != az;
        ax = host_in.ax; ay = host_in.ay; az = host_in.az;
        extern bool fig_notify_showing(void);
        static int turnsWas;                               // the knob turned: input too
        bool turned = host_in.knob_turns != turnsWas;
        turnsWas = host_in.knob_turns;
        if (s->moving || fig_notify_showing() || host_in.down || host_in.top || host_in.bottom || host_in.knob_down || turned || tilt || fig_locked()) busyAt = s->t;
        s->rest = s->t - busyAt >= 2.0 && rd == 0;      // (a reveal or a settling spring may take a second or more)
        // FIGOS_HOST_IDLE_LOG=1: each frame sent while the screen is at rest (what the idle budget counts)
        if (s->rest && px && getenv("FIGOS_HOST_IDLE_LOG")) fprintf(stderr, "idle: frame %d t %.3f sent %d px, screen %s\n", frame, s->t, px, s->screen);
    }
    if (opt.record && opt.recorded >= (opt.pace ? 3600 : 1800)) {         // a minute at 30 fps: enough for a GIF; long waits aren't videos
        fprintf(stderr, "record: stopped at 1800 frames (60 s); use record DIR / record stop in the scenario around what to film\n");
        opt.record = NULL;
    }
    if (opt.record && (frame % opt.record_every) == 0) {
        char p[600];
        static uint8_t rgb[NPX * 3];
        host_panel_rgb(rgb);
        snprintf(p, sizeof p, "%s/f%05d.png", opt.record, ++opt.recorded);
        png_write_rgb(p, rgb, FIG_W, FIG_H);
        // paced: one picture per refresh, the frame repeated for each period it stays on the glass (a GIF at the panel's
        // rate shows the board's cadence: 59.4, 29.7 and 19.8 fps, and the stutter of a late frame)
        if (opt.pace && prof.refresh_ms > 0) {
            if (opt.recorded == 1) { char q[600]; snprintf(q, sizeof q, "%s/fps.txt", opt.record); FILE *ff = fopen(q, "w"); if (ff) { fprintf(ff, "%.3f\n", 1000 / prof.refresh_ms); fclose(ff); } }
            for (int r = 1; r < s->k && opt.recorded < 3600; r++) {
                char q[600];
                snprintf(q, sizeof q, "%s/f%05d.png", opt.record, ++opt.recorded);
#ifdef _WIN32
                png_write_rgb(q, rgb, FIG_W, FIG_H);      // (MinGW has no link(): each repeat written whole)
#else
                if (link(p, q)) png_write_rgb(q, rgb, FIG_W, FIG_H);
#endif
            }
        }
    }
    if (film.n && film.got < film.n && film.skip-- <= 0) {
        film.img[film.got] = malloc(NPX * 3);
        host_panel_rgb(film.img[film.got]);
        film.h[film.got] = FIG_H;
        // the board's estimate in runs that price frames (--budget, --report: figos sim, figos check); a plain run (make
        // test's goldens) labels the frame alone, since the estimate scales the Mac's measured time and varies run to run
        if (opt.budget || opt.report) snprintf(film.label[film.got], sizeof film.label[0], "+%d · %.0f ms · k%d", film.got * film.every, s->est_ms, s->k);
        else snprintf(film.label[film.got], sizeof film.label[0], "+%d", film.got * film.every);
        // a film frame: the tint check only (its frame before the dither may be an earlier one's). Not during a screen
        // transition or while a blind grows or folds: the OS crossfades two layers there, and a tinted container half
        // faded over black reads as a tinted grey for a frame or two that no screen draws at rest
        extern bool fig__menu_settling(void);
        if (!fig__nav_transition()[0] && !fig__menu_settling()) { char nm[96]; snprintf(nm, sizeof nm, "%s+%d", film.name, film.got * film.every); colour_shot(nm, film.img[film.got], NULL); }
        if (film.leds) { uint8_t *im = leds_image(film.img[film.got], &film.h[film.got]); free(film.img[film.got]); film.img[film.got] = im; }
        film.got++;
        film.skip = film.every - 1;
    }
}

// ----- sheets: shots in order, films (frames of a motion) -----

static bool sheet_font_ready;
static void sheet_font(void)
{
    if (!sheet_font_ready) { stbtt_InitFont(&sheetFont, sans_ttf, stbtt_GetFontOffsetForIndex(sans_ttf, 0)); sheet_font_ready = true; }
}

/// n panels on a grid (cols across), each masked to the glass and scaled down by div (1 or 2), labelled.
/// hs: each image's height (NULL: all FIG_H); a taller one is a leds_image (as much wider: the margin round the panel
/// where the LEDs glow), its outside of the glass added to the sheet.
static bool compose(const char *path, const char *title, uint8_t **imgs, char (*labels)[32], int n, int cols, int div, const int *hs)
{
    if (n <= 0) return false;
    sheet_font();
    int maxh = FIG_H;
    for (int k = 0; hs && k < n; k++) if (hs[k] > maxh) maxh = hs[k];
    int pw = (FIG_W + maxh - FIG_H) / div, ph = maxh / div, lab = div > 1 ? 26 : LABH, rows = (n + cols - 1) / cols;
    int cw = pw + PAD, ch = ph + lab + PAD, W = PAD + (n < cols ? n : cols) * cw, H = HEAD + rows * ch + PAD;
    if (W < 900) W = 900;
    uint8_t *img = malloc((size_t)W * H * 3);
    for (size_t i = 0; i < (size_t)W * H; i++) { img[i * 3] = 0x2A; img[i * 3 + 1] = 0x2C; img[i * 3 + 2] = 0x2F; }
    host_sheet_text(img, W, H, PAD, 18, 28, title, 0xF4F5F6);
    for (int k = 0; k < n; k++) {
        int cx = PAD + (k % cols) * cw, cy = HEAD + (k / cols) * ch, ih = hs ? hs[k] : FIG_H;
        int m = (ih - FIG_H) / 2, iw = FIG_W + 2 * m;        // (a leds_image: the panel at (m, m))
        for (int y = 0; y < ih / div; y++)
            for (int x = 0; x < iw / div; x++) {
                int sx = x * div, sy = y * div;
                bool glass = sx >= m && sy >= m && sx < m + FIG_W && sy < m + FIG_H && on_glass(sx - m, sy - m);
                if (!glass && ih == FIG_H) continue;
                int acc[3] = { 0 };
                for (int j = 0; j < div; j++) for (int i = 0; i < div; i++) for (int c = 0; c < 3; c++) acc[c] += imgs[k][((sy + j) * iw + sx + i) * 3 + c];
                uint8_t *q = img + ((size_t)(cy + y) * W + cx + x) * 3;
                for (int c = 0; c < 3; c++) {
                    int v = acc[c] / (div * div) + (glass ? 0 : q[c]);     // (the LEDs' glows: over the sheet)
                    q[c] = (uint8_t)(v > 255 ? 255 : v);
                }
            }
        host_sheet_text(img, W, H, cx + 4, cy + ph + 5, div > 1 ? 17 : 21, labels[k], 0xC8CCD0);
    }
    bool ok = png_write_rgb(path, img, W, H);
    free(img);
    return ok;
}

static struct { int n; uint8_t *img[MAXCELLS]; char label[MAXCELLS][32]; int h[MAXCELLS]; } shots;
static void host_shot_keep(const char *name, const uint8_t *rgb)
{
    if (!opt.contact || shots.n == MAXCELLS) return;
    if (opt.leds && host_leds_shown()) shots.img[shots.n] = leds_image(rgb, &shots.h[shots.n]);
    else { shots.img[shots.n] = malloc(NPX * 3); memcpy(shots.img[shots.n], rgb, NPX * 3); shots.h[shots.n] = FIG_H; }
    snprintf(shots.label[shots.n], sizeof shots.label[0], "%s", name);
    shots.n++;
}

/// A failed expect: the panel now, on a sheet whose title says what was expected and what was there (expect-fail-LN.png).
static void expect_shot(const char *why)
{
    static uint8_t rgb[NPX * 3];
    host_panel_rgb(rgb);
    uint8_t *img[1] = { rgb };
    char lab[1][32], p[512], nm[48];
    snprintf(lab[0], sizeof lab[0], "frame %d, t %.2f s", frame, host_now());
    snprintf(nm, sizeof nm, "expect-fail-L%d", lineNo);
    outpath(p, sizeof p, nm, ".png");
    const char *base = strrchr(why, '/');
    compose(p, base ? base + 1 : why, img, lab, 1, 1, 1, NULL);
    fprintf(stderr, "  the screen then: %s\n", p);
    host_shot_keep(nm, rgb);
}

static void host_film(const char *name, int n, int every)
{
    memset(&film, 0, sizeof film);
    snprintf(film.name, sizeof film.name, "%s", name);
    film.n = n; film.every = every; film.leds = opt.leds && host_leds_shown();
    while (film.got < film.n) wait_s(0.001);
    char p[512], title[128];
    outpath(p, sizeof p, name, ".film.png");
    snprintf(title, sizeof title, "%s: %d frames, every %d (label: frame offset, estimated ms on %s)", name, n, every, prof.name);
    compose(p, title, film.img, film.label, film.got, opt.contact_div == 1 ? 6 : 8, opt.contact_div, film.leds ? film.h : NULL);
    for (int i = 0; i < film.got; i++) free(film.img[i]);
    film.n = 0;
}

// ----- the layout checks (sem.c's host_sem_check) on each screen that comes to rest -----
//
// A screen is at rest when a frame drawn is followed by a skipped one (nothing changed), with no finger down, no button,
// no transition, no dialog and the screen on. Each problem is reported once a run (by check, screen and label) with a
// shot: the panel with what's wrong boxed (red; what it meets amber), titled with the problem (layout-CHECK-N.png).
// Problems an --allow file accepts are printed as allowed and don't fail the run.
static struct { char key[160]; } layoutSeen[64];
static int nlayoutSeen;
static void layout_shot(const sem_problem_t *p, const char *name)
{
    static uint8_t rgb[NPX * 3];
    host_panel_rgb(rgb);
    for (int b = 0; b < p->nbox; b++) {                 // its box (the reference space) on the panel's pixels
        int x0 = (int)floorf(p->box[b][0] * FIG_REF_K) - 2, y0 = (int)floorf(p->box[b][1] * FIG_REF_K) - 2;
        int x1 = (int)ceilf(p->box[b][2] * FIG_REF_K) + 2, y1 = (int)ceilf(p->box[b][3] * FIG_REF_K) + 2;
        uint8_t col[3] = { 255, b ? 190 : 40, 40 };
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++) {
                if (x < 0 || y < 0 || x >= FIG_W || y >= FIG_H) continue;
                if (x > x0 + 1 && x < x1 - 1 && y > y0 + 1 && y < y1 - 1) continue;
                memcpy(rgb + (y * FIG_W + x) * 3, col, 3);
            }
    }
    uint8_t *img[1] = { rgb };
    char lab[1][32], path[512];
    snprintf(lab[0], sizeof lab[0], "frame %d, t %.2f s", frame, host_now());
    outpath(path, sizeof path, name, ".png");
    compose(path, p->msg, img, lab, 1, 1, 1, NULL);
}
static void layout_check(void)
{
    extern bool fig_locked(void);
    extern bool fig_notify_showing(void);
    if (!layoutDue || fig_nav_moving() || fig_dialog_any() || fig_notify_showing() || host_in.down || host_in.top || host_in.bottom || fig_locked()) return;
    layoutDue = false;
    layoutChecked++;
    static sem_problem_t P[32];
    // touch targets: 48 dp, in the reference space (96 at 466; at 240, 48 × 1.25 panel px = 116.5 reference px)
    int n = host_sem_check(P, 32, 48.0f * (float)prof.px_per_dp / FIG_REF_K);
    for (int i = 0; i < n; i++) {
        bool seen = false;
        for (int k = 0; k < nlayoutSeen; k++) if (!strcmp(layoutSeen[k].key, P[i].key)) seen = true;
        if (seen || nlayoutSeen == 64) continue;
        snprintf(layoutSeen[nlayoutSeen++].key, sizeof layoutSeen[0].key, "%s", P[i].key);
        char why[200] = "";
        if (allow_match(P[i].check, P[i].screen, P[i].label, why, sizeof why)) { layoutAllowed++; printf("layout allowed %s: %s (%s)\n", P[i].check, P[i].msg, why); continue; }
        char name[64], path[512];
        snprintf(name, sizeof name, "layout-%s-%d", P[i].check, ++layoutFails);
        layout_shot(&P[i], name);
        outpath(path, sizeof path, name, ".png");
        printf("layout FAIL %s: %s (frame %d): %s\n", P[i].check, P[i].msg, frame, path);
    }
}

/// figos-host colour PANEL.png [FRAME.png]...: the colour checks on pictures (shots of any build, a board shot); a
/// FRAME.png (the shot's .rgb.png) gives the dither-cast check its frame before the dither
static int cmd_colour(const char **pos, int npos)
{
    int bad = 0;
    for (int i = 0; i < npos; i++) {
        if (strstr(pos[i], ".rgb.png")) continue;
        int w, h, w2, h2;
        uint8_t *a = png_read_rgb(pos[i], &w, &h), *f = NULL;
        if (!a) { printf("can't read %s\n", pos[i]); return 2; }
        if (i + 1 < npos && strstr(pos[i + 1], ".rgb.png")) { f = png_read_rgb(pos[i + 1], &w2, &h2); if (f && (w2 != w || h2 != h)) { free(f); f = NULL; } }
        colour_problem_t P[4];
        int n = colour_check(a, f, w, h, P, 4);
        for (int k = 0; k < n; k++) printf("colour FAIL %s: %s: %s (box %d,%d-%d,%d)\n", P[k].check, pos[i], P[k].msg, P[k].box[0], P[k].box[1], P[k].box[2], P[k].box[3]);
        if (!n) printf("colour ok   %s\n", pos[i]);
        bad += n;
        free(a); free(f);
    }
    return bad ? 1 : 0;
}

static int budgets(const char *scn, bool print);
/// figos-host model FRAMES.txt [--profile P]: the cost model and the budgets on the frames another run wrote with
/// --frames (lines "frame t mac_draw_us px moving screen"): an older firmware's run, judged by this model.
static int cmd_model(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return 2; }
    char line[256];
    while (fgets(line, sizeof line, f)) {
        int fr, px, mv; float t, du; char scr[128] = "?";
        if (sscanf(line, "%d %f %f %d %d %127[^\n]", &fr, &t, &du, &px, &mv, scr) < 5) continue;
        if (nfs == capfs) { capfs = capfs ? capfs * 2 : 1024; fs = realloc(fs, sizeof *fs * capfs); }
        fstat_t *s = &fs[nfs++];
        memset(s, 0, sizeof *s);
        s->t = t; s->draw_us = du; s->px = px; s->moving = mv; s->screen = strdup(scr); s->what = "";
        s->send_ms = (float)(px * prof.send_ns / 1e6);
        s->draw_ms = (float)(du * prof.draw_scale / 1000);
        s->est_ms = px || du ? (float)((s->send_ms > s->draw_ms ? s->send_ms : s->draw_ms) + prof.overhead_ms) : 0;
        model_frame(s);
    }
    fclose(f);
    printf("%s: %d frames\n", path, nfs);
    return budgets(path, true) ? 1 : 0;
}

/// --pace: the frame loop waits until the next frame's refresh edge (os.c, host builds), so the fake clock moves as the
/// board's would: dt per frame is k periods and the shots, films and recordings show its cadence.
bool host_pace(double t_start)
{
    if (!opt.pace || !nfs) return false;
    double next = t_start + fs[nfs - 1].shown_ms / 1000.0;
    host_sleep_until(next > host_now() ? next : host_now() + 0.001);
    return true;
}
void host_pace_on(void) { opt.pace = true; }

// ----- the colour checks (colour.c) on each shot and film frame -----
//
// neutral-tint: a flat area shown as a grey that carries a tint (chroma 6-22 levels: a muddy warm grey); dither-cast:
// the panel's dither moving a flat area's R or B against G by 2 levels or more (needs the frame before the dither, which
// each shot has). Each problem once a run (by check and its colour, rounded), with colour-CHECK-N.png: the picture with
// the area boxed. --check fails on them; an --allow line "neutral-tint | SHOT | *" accepts one (the shot's name stands
// for the screen).

static char colourSeen[32][64];
static int ncolourSeen;
static void colour_shot(const char *name, const uint8_t *panel, const uint8_t *frame888)
{
    colour_problem_t P[4];
    int n = colour_check(panel, frame888, FIG_W, FIG_H, P, 4);
    for (int i = 0; i < n; i++) {
        char key[64], base[48];                   // once per check, shot (a film's frames: the film) and colour
        snprintf(base, sizeof base, "%s", name);
        char *plus = strchr(base, '+'); if (plus) *plus = 0;
        snprintf(key, sizeof key, "%s|%s|%.20s", P[i].check, base, strstr(P[i].msg, "(") ? strstr(P[i].msg, "(") : "");
        bool seen = false;
        for (int k = 0; k < ncolourSeen; k++) if (!strcmp(colourSeen[k], key)) seen = true;
        if (seen || ncolourSeen == 32) continue;
        snprintf(colourSeen[ncolourSeen++], sizeof colourSeen[0], "%s", key);
        char why[200];
        if (allow_match(P[i].check, name, P[i].msg, why, sizeof why)) { colourAllowed++; printf("colour allowed %s: %s: %s (%s)\n", P[i].check, name, P[i].msg, why); continue; }
        static uint8_t img[NPX * 3];
        memcpy(img, panel, sizeof img);
        for (int y = P[i].box[1] - 2; y <= P[i].box[3] + 1; y++)
            for (int x = P[i].box[0] - 2; x <= P[i].box[2] + 1; x++) {
                if (x < 0 || y < 0 || x >= FIG_W || y >= FIG_H) continue;
                if (x > P[i].box[0] - 1 && x < P[i].box[2] && y > P[i].box[1] - 1 && y < P[i].box[3]) continue;
                uint8_t *q = img + (y * FIG_W + x) * 3; q[0] = 255; q[1] = 40; q[2] = 40;
            }
        uint8_t *imgs[1] = { img };
        char lab[1][32], file[64], path[512], title[300];
        snprintf(lab[0], sizeof lab[0], "%s", name);
        snprintf(file, sizeof file, "colour-%s-%d", P[i].check, ++colourFails);
        outpath(path, sizeof path, file, ".png");
        snprintf(title, sizeof title, "%s: %s", name, P[i].msg);
        compose(path, title, imgs, lab, 1, 1, 1, NULL);
        printf("colour FAIL %s: %s: %s: %s\n", P[i].check, name, P[i].msg, path);
    }
}

// ----- the report and the budgets -----

static int cmpf(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return x < y ? -1 : x > y; }
static float pct(float *v, int n, float q) { if (!n) return 0; int i = (int)(q * (n - 1) + 0.5f); return v[i]; }

/// Writes the JSON report (when asked) and prints the budgets; returns the number broken.
static int budgets(const char *scn, bool print)
{
    int n = nfs, from = n > 3 ? 3 : 0;            // the first frames send the whole panel once (gfx_invalidate)
    int m = n - from;
    float *est = malloc(sizeof(float) * (m > 0 ? m : 1)), *pxs = malloc(sizeof(float) * (m > 0 ? m : 1));
    float *dr = malloc(sizeof(float) * (m > 0 ? m : 1));
    int slow = 0, stalls = 0, alphaRun = 0, alphaWorst = 0, fbCalls = 0, worst = -1;
    // slow: a frame on the glass longer than the budget, at the panel's refresh (two refreshes, 33.65 ms, is 29.7 fps:
    // on time); a motion (5 frames or more drawn in a row) whose median frame comes at under motion_fps is slow however
    // few its frames: a short bad transition isn't averaged away by the still frames around it
    double slowAt = (prof.refresh_ms > 0 ? fmax(prof.budget_ms, 2 * prof.refresh_ms) : prof.budget_ms) + 0.05;
    // Whose each frame is. The OS's own motion (s->what: a screen transition, a dialog, the top bar's blind, a
    // notification card, a system screen) is the OS's drawing: it is reported as "OS motion" and judged by the OS's own
    // make test (--os-budget). The app's smooth and no-stalls budgets count the rest: its screens on top. A frame on a
    // screen an allow line names ("smooth | SCREEN | *  # why") is excused from that budget alone, and counted for the line.
    char *own = calloc(n > 0 ? n : 1, 1);          // 0 the app's, 1 the OS's, 2 the app's but excused from smooth
    char *stallEx = calloc(n > 0 ? n : 1, 1);      // excused from no stalls
    struct { int key; char check[12], screen[64], why[200]; int frames, over; } use[16];
    int nuse = 0;
    for (int i = from; i < n; i++) {
        fstat_t *s = &fs[i];
        if (s->what && s->what[0]) { own[i] = 1; continue; }
        for (int c = 0; c < 2; c++) {
            char why[200];
            const char *ck = c ? "no stalls" : "smooth";
            int key = allow_find(ck, s->screen, "", why, sizeof why);
            if (key < 0) continue;
            if (c) stallEx[i] = 1; else own[i] = 2;
            int u = 0;
            while (u < nuse && use[u].key != key) u++;
            if (u == nuse && nuse < 16) {
                use[u].key = key; use[u].frames = use[u].over = 0; nuse++;
                snprintf(use[u].check, sizeof use[u].check, "%s", ck); snprintf(use[u].screen, sizeof use[u].screen, "%s", s->screen);
                snprintf(use[u].why, sizeof use[u].why, "%s", why);
            }
            if (u < nuse && s->px > 0) { use[u].frames++; use[u].over += c ? s->est_ms > prof.stall_ms : s->shown_ms > slowAt; }
        }
    }
    // the slowest motion (5 frames or more drawn in a row) of each owner: the app's (own 0) and the OS's (own 1)
    int mw0 = -1, mwn = 0, ow0 = -1, own_n = 0; double mwFps = 1e9, owFps = 1e9;
    for (int who = 0; who < 2; who++)
        for (int i = from, j; i < n; i = j) {
            for (j = i; j < n && fs[j].px > 0 && own[j] == who; j++) {}
            if (j - i >= 5) {
                // the motion's typical frame: the median time on the glass (its first frames, heavy once, don't make a
                // smooth motion slow; a motion slow throughout is slow however short)
                float sh[64]; int ns = 0;
                for (int q = i; q < j && ns < 64; q++) sh[ns++] = fs[q].shown_ms;
                qsort(sh, ns, sizeof(float), cmpf);
                double fps = 1000.0 / sh[ns / 2];
                if (who == 0 && fps < mwFps) { mwFps = fps; mw0 = i; mwn = j - i; }
                if (who == 1 && fps < owFps) { owFps = fps; ow0 = i; own_n = j - i; }
            }
            if (j == i) j++;
        }
    int judged = 0, osN = 0, osSlow = 0, osStalls = 0, osWorst = -1;
    char kinds[240] = "";                          // the OS's frames by kind: "push 38 (21 slow), dialog 63 (20 slow)"
    {   const char *kn[12]; int kc[12], ks[12], nk = 0;
        for (int i = from; i < n; i++) {
            if (own[i] != 1 || !fs[i].px) continue;
            int k = 0;
            while (k < nk && strcmp(kn[k], fs[i].what)) k++;
            if (k == nk) { if (nk == 12) continue; kn[k] = fs[i].what; kc[k] = ks[k] = 0; nk++; }
            kc[k]++; ks[k] += fs[i].shown_ms > slowAt;
        }
        for (int k = 0; k < nk; k++) {
            size_t l = strlen(kinds);
            snprintf(kinds + l, sizeof kinds - l, "%s%s %d (%d slow)", k ? ", " : "", kn[k], kc[k], ks[k]);
        }
    }
    for (int i = 0; i < n; i++) {
        fstat_t *s = &fs[i];
        alphaRun = s->alpha > prof.alpha_share ? alphaRun + 1 : 0;
        if (alphaRun > alphaWorst) alphaWorst = alphaRun;
        fbCalls += s->fb;                         // the app's calls count from the first frame
        if (i < from) continue;                   // the timing ones skip boot's first sends
        est[i - from] = s->est_ms; pxs[i - from] = (float)s->px; dr[i - from] = s->draw_us;
        if (own[i] == 1) {
            if (s->px) osN++;
            osSlow += s->shown_ms > slowAt; osStalls += s->est_ms > prof.stall_ms;
            if (osWorst < 0 || s->est_ms > fs[osWorst].est_ms) osWorst = i;
            continue;
        }
        if (own[i] == 0) { judged++; if (s->shown_ms > slowAt) slow++; }   // on the glass longer than two refreshes
        if (!stallEx[i]) {
            if (s->est_ms > prof.stall_ms) stalls++;
            if (worst < 0 || s->est_ms > fs[worst].est_ms) worst = i;
        }
    }
    qsort(est, m, sizeof(float), cmpf); qsort(pxs, m, sizeof(float), cmpf); qsort(dr, m, sizeof(float), cmpf);
    size_t live0 = host_heap_live(false), live1 = host_heap_live(true);
    // the most held at once since the app opened (peaks are reset at open), above what was live then
    long appInt = appOpenedAt >= 0 ? (long)host_heap_peak(false) - (long)heapAtOpen[0] : 0;
    long appPs = appOpenedAt >= 0 ? (long)host_heap_peak(true) - (long)heapAtOpen[1] : 0;
    // idle: per screen, the pixels sent a second while it stood still. A frame sends the box of everything drawn, and a
    // change goes out twice (the frame, then the next one for the other buffer), so a screen that shows seconds sends about
    // two whole frames a second (~344k px on the round glass); a still one sends nothing
    struct { const char *s; double px, t; } idle[32];
    int nidle = 0;
    for (int i = from; i < n; i++) {
        if (!fs[i].rest) continue;
        int k = 0;
        while (k < nidle && strcmp(idle[k].s, fs[i].screen)) k++;
        if (k == nidle) { if (nidle == 32) continue; idle[k].s = fs[i].screen; idle[k].px = idle[k].t = 0; nidle++; }
        idle[k].px += fs[i].px;
        idle[k].t += i + 1 < n ? fs[i + 1].t - fs[i].t : 1.0 / 30;
    }
    // the rate over the time at rest plus a second (a change once a second, seen n times in n − 1 seconds, counts as once a
    // second); screens at rest for under a second aren't judged
    // (a screen its allow list names for idle is printed as allowed and left out; the worst of the others is judged)
    int iw = -1;
#define IDLE_RATE(k) (idle[k].px / (idle[k].t + 1.0))
    for (int k = 0; k < nidle; k++) {
        if (idle[k].t < 1.0) continue;
        char idleWhy[200];
        if (IDLE_RATE(k) > prof.idle_px_s && allow_match("idle", idle[k].s, "", idleWhy, sizeof idleWhy)) {
            if (print) printf("  allowed idle: screen %s sends %.0f px a second at rest (%s)\n", idle[k].s, IDLE_RATE(k), idleWhy);
            continue;
        }
        if (iw < 0 || IDLE_RATE(k) > IDLE_RATE(iw)) iw = k;
    }
    double idleRate = iw >= 0 ? IDLE_RATE(iw) : 0;
    struct { const char *name; bool broken, timing, info; char why[480]; } B[14];
    int nb = 0;
#define BUDGET(nm, cond, ...) do { B[nb].name = nm; B[nb].broken = (cond); B[nb].timing = B[nb].info = false; snprintf(B[nb].why, sizeof B[nb].why, __VA_ARGS__); nb++; } while (0)
    float slowShare = judged ? (float)slow / judged : 0;
    bool badMotion = mw0 >= 0 && mwFps < prof.motion_fps;
    bool smoothBad = slowShare > prof.slow_share || badMotion, stallBad = stalls > 0;
    BUDGET("smooth", smoothBad, "%d of %d frames (%.0f%%) on the glass over %.1f ms on %s (at most %.0f%%); "
           "the slowest motion %.1f fps over %d frames from frame %d (%s; at least %.0f fps)", slow, judged, slowShare * 100, slowAt,
           prof.name, prof.slow_share * 100, mw0 >= 0 ? mwFps : 0, mwn, mw0 + 1, mw0 >= 0 ? fs[mw0].screen : "-", prof.motion_fps);
    B[nb - 1].timing = true;
    BUDGET("no stalls", stallBad, "%d frames over %.0f ms (worst %.1f ms, frame %d, screen %s)", stalls, prof.stall_ms,
           worst >= 0 ? fs[worst].est_ms : 0, worst + 1, worst >= 0 ? fs[worst].screen : "-");
    B[nb - 1].timing = true;
    // the OS's motion, by the same rules on its frames. An app's run prints it and doesn't count it: it is the OS's to fix.
    // figOS's make test (--os-budget) judges it: against the scenario's line in the baseline (--os-baseline FILE: "NAME
    // SLOW% WORST_MS", the numbers the OS's motion had when it was written) where it has one, a run failing when its share
    // of slow frames grows by more than 10 points or its worst frame by more than 30 %; by the rules themselves where not
    {   float osShare = osN ? (float)osSlow / osN : 0, osWorstMs = osWorst >= 0 ? fs[osWorst].est_ms : 0;
        bool osMiss = osShare > prof.slow_share || (ow0 >= 0 && owFps < prof.motion_fps) || osStalls > 0, osBad = osMiss;
        char base[120] = "";
        const char *nm = scn ? strrchr(scn, '/') : NULL;
        char name[96]; snprintf(name, sizeof name, "%s", nm ? nm + 1 : scn ? scn : "");
        char *dot = strrchr(name, '.'); if (dot) *dot = 0;
        if (opt.os_baseline) {
            FILE *bf = fopen(opt.os_baseline, "r");
            char ln[200], bn[96]; float bs, bw;
            while (bf && fgets(ln, sizeof ln, bf))
                if (ln[0] != '#' && sscanf(ln, "%95s %f %f", bn, &bs, &bw) == 3 && !strcmp(bn, name)) {
                    osBad = osShare * 100 > bs + 10 || osWorstMs > fmaxf(bw * 1.3f, (float)prof.stall_ms);
                    snprintf(base, sizeof base, "; the baseline: %.0f%% slow, worst %.1f ms (%s)", bs, bw, osBad ? "worse" : "no worse");
                    break;
                }
            if (bf) fclose(bf);
        }
        if (opt.os_record) {                          // (make os-baseline: this run's numbers as the scenario's line)
            FILE *rf = fopen(opt.os_record, "a");
            if (rf) { fprintf(rf, "%s %.0f %.1f\n", name, osShare * 100, osWorstMs); fclose(rf); }
        }
        if (!osN) BUDGET("OS motion", false, "none in this run");
        else BUDGET("OS motion", opt.os_budget && osBad, "%d frames of the OS's motion (%s): %d (%.0f%%) over %.1f ms; the slowest %.1f fps over "
                    "%d frames from frame %d (%s on %s); %d over %.0f ms (worst %.1f ms, frame %d, %s)%s%s", osN, kinds, osSlow, osShare * 100, slowAt,
                    ow0 >= 0 ? owFps : 0, own_n, ow0 + 1, ow0 >= 0 ? fs[ow0].what : "-", ow0 >= 0 ? fs[ow0].screen : "-", osStalls, prof.stall_ms,
                    osWorstMs, osWorst + 1, osWorst >= 0 ? fs[osWorst].what : "-", base,
                    opt.os_budget ? (osMiss ? "; misses the smooth and no-stalls rules (a known OS item: design/os/performance.md)" : "")
                                  : ": the OS's drawing, not counted in the app's budgets (figOS's make test judges it)");
        B[nb - 1].timing = true; B[nb - 1].info = !opt.os_budget && osMiss; }
    BUDGET("no full-screen alpha", alphaWorst >= prof.alpha_frames, "the app painted over %.0f%% of the panel translucent for %d frames in a row (limit %d)",
           prof.alpha_share * 100, alphaWorst, prof.alpha_frames);
    BUDGET("idle", idleRate > prof.idle_px_s, "a still screen sent %.0f px a second (screen %s, %.1f s at rest; limit %.0f): "
           "redraw only when what it shows changes (whole seconds, whole pixels; a part that moves on its own: .draw_moving)", idleRate, iw >= 0 ? idle[iw].s : "-",
           iw >= 0 ? idle[iw].t : 0, prof.idle_px_s);
    BUDGET("no frame-buffer access", fbCalls > 0, "the app called gfx_rgb() %d times (draw through the toolkit: widgets.h, text.h)", fbCalls);
    BUDGET("internal RAM", appOpenedAt >= 0 && appInt > prof.internal_kb * 1024, "at most %.1f KB more internal heap than when the app opened (limit %.0f KB; use MALLOC_CAP_SPIRAM)",
           appInt / 1024.0, prof.internal_kb);
    BUDGET("PSRAM", appOpenedAt >= 0 && appPs > prof.psram_kb * 1024, "at most %.1f KB more PSRAM heap than when the app opened, the OS's text and icon caches included (limit %.0f KB)", appPs / 1024.0, prof.psram_kb);
    BUDGET("no firmware errors", host_errors > 0, "%d ESP_LOGE lines", host_errors);
    { extern int host_alloc_fails; extern char host_alloc_fail_first[];
      BUDGET("no failed allocations", host_alloc_fails > 0, "%d allocations found no room (the first: %s); the board's free memory at boot with a large app loaded and Wi-Fi up: %.0f KB internal, %.0f KB PSRAM",
             host_alloc_fails, host_alloc_fails ? host_alloc_fail_first : "-", prof.internal_free_kb, prof.psram_free_kb); }
    BUDGET("no stale pixels", chk.staleFrames > 0, "%d frames started with pixels left over (drawn outside what gfx sends)", chk.staleFrames);
    // each allow line that excused frames, and how many (a line that excused none is stale: delete it)
    if (print)
        for (int u = 0; u < nuse; u++)
            printf("  allowed %s: screen %s, %d frames drawn, %d of them %s (%s)\n", use[u].check, use[u].screen, use[u].frames, use[u].over,
                   strcmp(use[u].check, "smooth") ? "over the stall limit" : "slow", use[u].why);
    // The timing ones (smooth, no stalls, OS motion) scale this machine's draw time by the profile's draw_scale, a factor
    // for the reference Mac: on a machine of another speed (a slower or busy computer) FIGOS_HOST_TIMING=warn prints them without
    // failing the run.
    // The OS motion line compares with tools/host/os-motion.txt, recorded on one Mac: the same tree measures 18 to 35 %
    // slow there from run to run with the Mac's load, so it warns unless FIGOS_HOST_TIMING=strict (to judge a change to
    // the OS's motion on an idle Mac).
    const char *tw = getenv("FIGOS_HOST_TIMING");
    bool timingWarn = tw && !strcmp(tw, "warn");
    bool osStrict = tw && !strcmp(tw, "strict");
    int broken = 0;
    for (int i = 0; i < nb; i++) {                // (--os-budget alone: only the OS's motion counts)
        bool os = !strcmp(B[i].name, "OS motion");
        broken += B[i].broken && !(timingWarn && B[i].timing) && !(os && !osStrict) && (opt.budget || os);
    }
    if (print) {
        printf("budgets on %s%s:\n", prof.name, prof.calibrated ? "" : " (draw cost not calibrated on the board yet: estimates)");
        for (int i = 0; i < nb; i++)
            if (opt.budget || !strcmp(B[i].name, "OS motion"))
            printf("  %s %-24s %s\n", B[i].broken ? ((timingWarn && B[i].timing) || (!strcmp(B[i].name, "OS motion") && !osStrict) ? "warn" : "FAIL") : B[i].info ? "os  " : "ok  ", B[i].name, B[i].why);
        printf("  frames %d; estimated ms p50 %.1f p95 %.1f max %.1f; px sent p50 %.0f p95 %.0f; Mac draw µs p50 %.0f p95 %.0f\n", m,
               pct(est, m, 0.5f), pct(est, m, 0.95f), m ? est[m - 1] : 0, pct(pxs, m, 0.5f), pct(pxs, m, 0.95f), pct(dr, m, 0.5f), pct(dr, m, 0.95f));
    }
    if (opt.report) {
        FILE *f = fopen(opt.report, "w");
        if (f) {
            fprintf(f, "{\n  \"scenario\": \"%s\",\n  \"profile\": \"%s\",\n  \"calibrated\": %s,\n  \"frames\": %d,\n  \"seconds\": %.3f,\n", scn ? scn : "",
                    prof.name, prof.calibrated ? "true" : "false", m, host_now());
            fprintf(f, "  \"estimated_ms\": { \"p50\": %.2f, \"p95\": %.2f, \"max\": %.2f, \"budget\": %.2f },\n", pct(est, m, 0.5f), pct(est, m, 0.95f), m ? est[m - 1] : 0, prof.budget_ms);
            { int kh[5] = { 0 }; for (int i = from; i < n; i++) if (fs[i].px) kh[fs[i].k > 4 ? 4 : fs[i].k]++;
              fprintf(f, "  \"refreshes_per_frame\": { \"1\": %d, \"2\": %d, \"3\": %d, \"4+\": %d },\n", kh[1], kh[2], kh[3], kh[4]);
              fprintf(f, "  \"slowest_motion\": { \"fps\": %.1f, \"frames\": %d, \"first_frame\": %d, \"screen\": \"%s\" },\n", mw0 >= 0 ? mwFps : 0, mwn, mw0 + 1, mw0 >= 0 ? fs[mw0].screen : "");
              fprintf(f, "  \"os_motion\": { \"frames\": %d, \"slow\": %d, \"over_stall\": %d, \"slowest_fps\": %.1f, \"slowest_kind\": \"%s\", \"by_kind\": \"%s\" },\n",
                      osN, osSlow, osStalls, ow0 >= 0 ? owFps : 0, ow0 >= 0 ? fs[ow0].what : "", kinds); }
            fprintf(f, "  \"px_sent\": { \"p50\": %.0f, \"p95\": %.0f, \"max\": %.0f },\n", pct(pxs, m, 0.5f), pct(pxs, m, 0.95f), m ? pxs[m - 1] : 0);
            fprintf(f, "  \"mac_draw_us\": { \"p50\": %.0f, \"p95\": %.0f },\n", pct(dr, m, 0.5f), pct(dr, m, 0.95f));
            fprintf(f, "  \"idle\": [");
            for (int k = 0; k < nidle; k++) fprintf(f, "%s{ \"screen\": \"%s\", \"seconds\": %.2f, \"px_per_s\": %.0f }", k ? ", " : "", idle[k].s, idle[k].t, IDLE_RATE(k));
            fprintf(f, "],\n");
            fprintf(f, "  \"heap\": { \"internal_live\": %zu, \"internal_peak\": %zu, \"psram_live\": %zu, \"psram_peak\": %zu, \"app_internal\": %ld, \"app_psram\": %ld },\n",
                    live0, host_heap_peak(false), live1, host_heap_peak(true), appInt, appPs);
            fprintf(f, "  \"budgets\": [\n");
            for (int i = 0; i < nb; i++) fprintf(f, "    { \"name\": \"%s\", \"ok\": %s, \"detail\": \"%s\" }%s\n", B[i].name, B[i].broken ? "false" : "true", B[i].why, i + 1 < nb ? "," : "");
            fprintf(f, "  ],\n  \"slow_frames\": [");
            int k = 0;
            for (int i = from; i < n && k < 20; i++)
                if (fs[i].est_ms > prof.budget_ms + 0.05)
                    fprintf(f, "%s\n    { \"frame\": %d, \"t\": %.3f, \"screen\": \"%s\", \"moving\": %s, \"os\": \"%s\", \"est_ms\": %.1f, \"px\": %d, \"mac_draw_us\": %.0f }",
                            k++ ? "," : "", i + 1, fs[i].t, fs[i].screen, fs[i].moving ? "true" : "false", fs[i].what ? fs[i].what : "", fs[i].est_ms, fs[i].px, fs[i].draw_us);
            fprintf(f, "%s]\n}\n", k ? "\n  " : "");
            fclose(f);
        }
    }
    free(est); free(pxs); free(dr); free(own); free(stallEx);
    return broken;
}

void host_frame_info(float *est, float *budget, const char **screen, int *frames)
{
    *est = nfs ? fs[nfs - 1].est_ms : 0; *budget = (float)prof.budget_ms;
    *screen = fig_nav_depth() ? fig_nav_top()->name : "?"; *frames = nfs;
}
bool host_on_glass(int x, int y) { return on_glass(x, y); }
double host_glass_mm(void) { return prof.glass_mm; }

/// After a run: the budgets (and the report), and the contact sheet of its shots; returns the budgets broken.
static int run_finish(const char *scn)
{
    int broken = 0;
    if (opt.budget || opt.os_budget || opt.report) broken = budgets(scn, opt.budget || opt.os_budget);
    if (opt.contact && shots.n) {
        char title[256];
        const char *base = strrchr(scn, '/');
#ifdef _WIN32
        const char *bs = strrchr(scn, '\\');
        if (bs && (!base || bs > base)) base = bs;
#endif
        snprintf(title, sizeof title, "%s on %s: %d shots", base ? base + 1 : scn, prof.name, shots.n);
        bool tall = false;
        for (int i = 0; i < shots.n; i++) tall |= shots.h[i] != FIG_H;
        if (compose(opt.contact, title, shots.img, shots.label, shots.n, opt.contact_div == 1 ? 4 : shots.n > 8 ? 6 : 4, opt.contact_div, tall ? shots.h : NULL)) printf("contact sheet: %s\n", opt.contact);
    }
    return broken;
}

// ----- one command from the simulator's control socket or window: the scenario language, replies a line -----

int host_command(const char *line, char *reply, size_t n)
{
    jmp_buf j;
    bad_jmp = &j;
    if (setjmp(j)) { bad_jmp = NULL; snprintf(reply, n, "err %s", bad_msg); return 1; }
    char b[1024];
    snprintf(b, sizeof b, "%s", line);
    char cmd[32] = "", a[256] = "";
    sscanf(b, "%31s %255s", cmd, a);
    snprintf(reply, n, "ok");
    if (!strcmp(cmd, "info")) {
        const fig_app_t *fg = fig_app_foreground();
        fstat_t *s = nfs ? &fs[nfs - 1] : NULL;
        snprintf(reply, n, "ok {\"screen\": \"%s\", \"app\": \"%s\", \"depth\": %d, \"moving\": %s, \"frame\": %d, \"t\": %.3f, "
                           "\"est_ms\": %.1f, \"profile\": \"%s\", \"out\": \"%s\"}", fig_nav_depth() ? fig_nav_top()->name : "?", fg ? fg->id : "system",
                 fig_nav_depth(), fig_nav_moving() ? "true" : "false", frame, host_now(), s ? s->est_ms : 0, prof.name, opt.out ? opt.out : ".");
    } else if (!strcmp(cmd, "log")) {
        int k = atoi(a);
        if (k <= 0) k = 20;
        if (k > HOST_LOG_RING) k = HOST_LOG_RING;
        if (k > host_log_n) k = host_log_n;
        size_t o = (size_t)snprintf(reply, n, "ok %d", k);
        for (int i = host_log_n - k; i < host_log_n && o < n - 2; i++) o += (size_t)snprintf(reply + o, n - o, "\n%s", host_log_ring[i % HOST_LOG_RING]);
    } else if (!strcmp(cmd, "leds") && !a[0]) {   // leds: what the LEDs were sent now (as the board's console: "ok leds RRGGBB …")
        size_t o = (size_t)snprintf(reply, n, "ok leds");
        for (int i = 0; i < host_led_n && i < 16 && o < n - 8; i++)
            o += (size_t)snprintf(reply + o, n - o, " %02x%02x%02x", host_leds[3 * i], host_leds[3 * i + 1], host_leds[3 * i + 2]);
    } else if (!strcmp(cmd, "budgets")) {
        snprintf(reply, n, "ok %d broken", budgets(NULL, true));
    } else {
        run_line(b);
        if (!strcmp(cmd, "shot")) { char p[512]; outpath(p, sizeof p, a, ".png"); snprintf(reply, n, "ok %s", p); }
        if (!strcmp(cmd, "film")) { char p[512]; outpath(p, sizeof p, a, ".film.png"); snprintf(reply, n, "ok %s", p); }
    }
    bad_jmp = NULL;
    return 0;
}

// ----- comparing two PNGs -----

static int cmd_compare(const char *pa, const char *pb, const char *pd, int tol, double maxFrac)
{
    int wa, ha, wb, hb;
    uint8_t *a = png_read_rgb(pa, &wa, &ha), *b = png_read_rgb(pb, &wb, &hb);
    if (!a) { printf("FAIL %s: can't read\n", pa); return 2; }
    if (!b) { printf("FAIL %s: can't read %s\n", pa, pb); return 2; }
    if (wa != wb || ha != hb) { printf("FAIL %s: %d × %d, golden %d × %d\n", pa, wa, ha, wb, hb); return 1; }
    long n = 0;
    int maxd = 0;
    uint8_t *d = malloc((size_t)wa * ha * 3);
    for (long i = 0; i < (long)wa * ha; i++) {
        int m = 0;
        for (int k = 0; k < 3; k++) { int v = abs(a[i * 3 + k] - b[i * 3 + k]); if (v > m) m = v; }
        if (m > maxd) maxd = m;
        int g = (a[i * 3] + a[i * 3 + 1] + a[i * 3 + 2]) / 9;          // the picture, dim and grey
        if (m > tol) { n++; d[i * 3] = 255; d[i * 3 + 1] = 40; d[i * 3 + 2] = 40; }
        else if (m > 0) { d[i * 3] = 255; d[i * 3 + 1] = 200; d[i * 3 + 2] = 40; }   // under the tolerance: amber
        else d[i * 3] = d[i * 3 + 1] = d[i * 3 + 2] = (uint8_t)g;
    }
    double frac = (double)n / ((double)wa * ha);
    bool pass = frac <= maxFrac;
    // by colour regions too: a flat area whose mean colour moved by more than 2.5 levels fails, though each of its pixels
    // may be inside ±8 (the dither's amplitude) and the area under 0.1 %: a colour cast can't pass
    int cbox[4]; float shift[3];
    int cblocks = tol > 0 ? colour_compare(a, b, wa, ha, cbox, shift) : 0;
    if (cblocks >= COLOUR_REGION_BLOCKS) {
        pass = false;
        for (int y = cbox[1]; y < cbox[3]; y++)
            for (int x = cbox[0]; x < cbox[2]; x++) if (x == cbox[0] || x == cbox[2] - 1 || y == cbox[1] || y == cbox[3] - 1) { uint8_t *q = d + ((size_t)y * wa + x) * 3; q[0] = 40; q[1] = 120; q[2] = 255; }
        printf("FAIL %s: a flat area's colour moved R %+.1f G %+.1f B %+.1f levels over %d px at %d,%d-%d,%d (blue box in the diff)\n", pa, shift[0], shift[1],
               shift[2], cblocks * 64, cbox[0], cbox[1], cbox[2], cbox[3]);
        png_write_rgb(pd, d, wa, ha);
    }
    if (n || maxd) png_write_rgb(pd, d, wa, ha);
    printf("%s %s: %ld px over ±%d (%.4f%%), largest difference %d%s%s\n", pass ? "ok  " : "FAIL", pa, n, tol, frac * 100, maxd,
           n || maxd ? ", diff " : "", n || maxd ? pd : "");
    return pass ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: figos-host run SCENARIO --out DIR [--seed N] [--check] [--fresh] [--hashes FILE] [--dump-frame K]\n"
                        "       figos-host sheet --out FILE.png [--seed N]\n"
                        "       figos-host compare A.png GOLDEN.png DIFF.png [--tol T] [--max FRACTION]\n"
                        "       figos-host sim [SCENARIO] [--out DIR] [--profile P.json] [--settings FILE] [--sim-opt headless|socket=PATH|zoom=Z]\n"
                        "  run also takes --record DIR [--record-every N], --report FILE.json, --budget, --contact FILE.png, --profile P.json, --no-leds\n");
        return 2;
    }
    uint64_t seed = 1;
    int tol = 8;
    double maxFrac = 0.001;
    const char *pos[32] = { 0 };
    int npos = 0;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--out") && i + 1 < argc) opt.out = argv[++i];
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed = strtoull(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--check")) opt.check = true;
        else if (!strcmp(argv[i], "--fresh")) { opt.fresh = true; gfx_skip_off = true; }   // the reference: every frame drawn and sent
        else if (!strcmp(argv[i], "--hashes") && i + 1 < argc) opt.hashes = fopen(argv[++i], "w");
        else if (!strcmp(argv[i], "--dump-frame") && i + 1 < argc) { if (opt.ndump < 64) opt.dump[opt.ndump++] = atoi(argv[++i]); }
        else if (!strcmp(argv[i], "--tol") && i + 1 < argc) tol = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--max") && i + 1 < argc) maxFrac = atof(argv[++i]);
        else if (!strcmp(argv[i], "-v")) host_verbose = 1;
        else if (!strcmp(argv[i], "--record") && i + 1 < argc) opt.record = argv[++i];
        else if (!strcmp(argv[i], "--record-every") && i + 1 < argc) opt.record_every = atoi(argv[++i]) < 1 ? 1 : atoi(argv[i]);
        else if (!strcmp(argv[i], "--report") && i + 1 < argc) opt.report = argv[++i];
        else if (!strcmp(argv[i], "--budget")) opt.budget = true;
        else if (!strcmp(argv[i], "--os-budget")) opt.os_budget = true;
        else if (!strcmp(argv[i], "--os-baseline") && i + 1 < argc) opt.os_baseline = argv[++i];
        else if (!strcmp(argv[i], "--os-record") && i + 1 < argc) opt.os_record = argv[++i];
        else if (!strcmp(argv[i], "--pace")) opt.pace = true;
        else if (!strcmp(argv[i], "--glass")) opt.glass = true;
        else if (!strcmp(argv[i], "--leds")) opt.leds = true;          // (the default: kept for old command lines)
        else if (!strcmp(argv[i], "--no-leds")) opt.leds = false;
        else if (!strcmp(argv[i], "--contact-scale") && i + 1 < argc) opt.contact_div = atoi(argv[++i]) == 1 ? 1 : 2;
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) opt.frames = fopen(argv[++i], "w");
        else if (!strcmp(argv[i], "--allow") && i + 1 < argc) { if (opt.nallow < 4) opt.allow[opt.nallow++] = argv[++i]; }
        else if (!strcmp(argv[i], "--contact") && i + 1 < argc) opt.contact = argv[++i];
        else if (!strcmp(argv[i], "--profile") && i + 1 < argc) { if (!profile_load(argv[++i])) return 2; }
        else if (!strcmp(argv[i], "--settings") && i + 1 < argc) host_settings_load(argv[++i]);
        else if (!strcmp(argv[i], "--sim-opt") && i + 1 < argc) host_sim_opt(argv[++i]);
        else if (npos < 32) pos[npos++] = argv[i];
    }
    if (!strcmp(argv[1], "colour")) return cmd_colour(pos, npos);
    if (!strcmp(argv[1], "compare")) {
        if (npos < 3) { fprintf(stderr, "compare needs A GOLDEN DIFF\n"); return 2; }
        return cmd_compare(pos[0], pos[1], pos[2], tol, maxFrac);
    }
    if (opt.record) mkdir(opt.record, 0755);
    if (opt.out && strcmp(argv[1], "sheet")) {
        char d[1024];
        snprintf(d, sizeof d, "%s", opt.out);
        for (char *p = d + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(d, 0755); *p = '/'; }
        mkdir(d, 0755);
    }
    bool sim = !strcmp(argv[1], "sim");
    if (!sim) { setenv("TZ", "UTC0", 1); tzset(); }     // the simulator keeps the Mac's time zone and clock
    if (sim) { host_realtime = 1; host_verbose = 1; }
    host_rtos_init();
    host_seed(seed);
    int r;
    if (sim) {
        host_task_start(main_task, "main", 1, NULL);
        r = host_sim(pos[0]);                     // the window and/or the control socket, until quit
    }
    else if (!strcmp(argv[1], "run") && npos >= 1) r = cmd_run(pos[0]);
    else if (!strcmp(argv[1], "model") && npos >= 1) r = cmd_model(pos[0]);
    else if (!strcmp(argv[1], "colour") && npos >= 1) r = cmd_colour(pos, npos);
    else if (!strcmp(argv[1], "sheet")) r = cmd_sheet(opt.out ? opt.out : "sheet.png");
    else if (!strcmp(argv[1], "textview-test")) { extern int textview_test(void); r = textview_test(); }
    else if (!strcmp(argv[1], "sys-test")) { extern int sys_test(void); r = sys_test(); }
    else if (!strcmp(argv[1], "link-test")) { extern int link_test(void); r = link_test(); }
#ifndef _WIN32
    else if (!strcmp(argv[1], "wasm-test")) { extern int wasm_test(void); r = wasm_test(); }   // installed apps (src/wasm_test.c)
#endif
    else { fprintf(stderr, "unknown command %s\n", argv[1]); return 2; }
    if (opt.hashes) fclose(opt.hashes);
    if (opt.frames) fclose(opt.frames);
    fflush(stdout);
    _exit(r);                       // the firmware's tasks are parked on their waits: leave them there
}
