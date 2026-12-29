// See recovery.h: reset reasons, attribution, the streak, quarantine, safe mode, the resets.
#include "fig_os.h"
#include "recovery.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "console.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "logring.h"
#include "figos.h"
#include "cdinfo.h"
#include "part.h"
#include "recstore.h"
#include "settings.h"

#ifndef HOST
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#else
#include "esp_attr.h"
#include "esp_system.h"
#endif

static const char *TAG = "recovery";

#define SYSREC_VERSION 1

// ----- RTC memory: what a panic or a watchdog reset leaves for the next boot -----

#define RTC_MAGIC 0x52435246u                // "FRCR"
enum { CT_NONE, CT_APP_PANIC, CT_APP_HANG, CT_BOOT, CT_FREEZE, CT_IRQ };
typedef struct {
    uint32_t magic, fw;                      // fw: this firmware's (the ELF's SHA-256, first 4 bytes): a pointer from
    const void *volatile blame;              //   another build means nothing
    uint32_t loop;                           // the frame loop's task (its TCB), for the core dump's crashed task
    uint8_t crash_start;                     // the console's `crash app ID hang start`: only inside its on_start
    uint8_t crash_test, cut_step;            // the console's tests: `crash …`, `reset … cut N`
    uint32_t crash_app;                      // the app to crash (a hash of its id)
} rtcrec_t;
#ifndef HOST
static RTC_NOINIT_ATTR rtcrec_t rtc;
#else
static rtcrec_t rtc;
#endif

static uint32_t hash_id(const char *s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h; }

static uint32_t fw_id(void)
{
#ifndef HOST
    const esp_app_desc_t *d = esp_app_get_description();
    return d->app_elf_sha256[0] | d->app_elf_sha256[1] << 8 | d->app_elf_sha256[2] << 16 | (uint32_t)d->app_elf_sha256[3] << 24;
#else
    return 1;
#endif
}

const void *fig__blame_push(const fig_app_t *app) { const void *was = rtc.blame; rtc.blame = app; return was; }
void fig__blame_pop(const void *was) { rtc.blame = was; }
static const fig_app_t *app_by_ptr(const void *p);
/// The id of the app whose callback runs now (NULL: the OS's own code).
const char *fig__blamed_id(void) { const fig_app_t *a = app_by_ptr(rtc.blame); return a ? a->id : NULL; }

// ----- the system record -----

static struct { fig_sysrec_t R; recstore_t RS; char why[96], lastBoot[64]; } *G;   // PSRAM (internal RAM is the scarce kind)
#define R (G->R)
#define RS (G->RS)
#define why (G->why)
#define lastBoot (G->lastBoot)
static bool haveRec;                         // the partition is there (layout 2)
static bool safe, resetting, stuckReset;

static bool save(void)
{
    if (!haveRec) return false;
    bool ok = rec_write(&RS, &R, sizeof R);
    if (!ok) ESP_LOGE(TAG, "the system record wasn't written");
    return ok;
}

// ----- the policy (pure: recovery_test.c) -----

static int q_find(const fig_sysrec_t *r, const char *id)
{
    for (int i = 0; i < RECOVERY_QMAX; i++) if (r->q[i].id[0] && !strncmp(r->q[i].id, id, RECOVERY_ID)) return i;
    return -1;
}

static int h_find(const fig_sysrec_t *r, const char *id)
{
    for (int i = 0; i < RECOVERY_QMAX; i++) if (r->hist[i].id[0] && !strncmp(r->hist[i].id, id, RECOVERY_ID)) return i;
    return -1;
}
int recovery_app_faults(const fig_sysrec_t *r, const char *id) { int k = h_find(r, id); return k < 0 ? 0 : r->hist[k].n; }

bool recovery_policy_boot(fig_sysrec_t *r, bool fault, const char *app, const char **quarantined)
{
    *quarantined = "";
    if (fault) {
        if (r->streak < 255) r->streak++;
        if (r->faults < 65535) r->faults++;
        snprintf(r->last_app, sizeof r->last_app, "%s", app ? app : "");
        if (app && app[0]) {
            // the app's own history (not the streak's: an app crashing after a minute every boot counts up here too)
            int k = h_find(r, app);
            if (k < 0) {                                       // a free slot, else the one with the fewest faults
                k = 0;
                for (int i = 0; i < RECOVERY_QMAX; i++) { if (!r->hist[i].id[0]) { k = i; break; } if (r->hist[i].n < r->hist[k].n) k = i; }
                memset(&r->hist[k], 0, sizeof r->hist[k]);
                snprintf(r->hist[k].id, sizeof r->hist[k].id, "%s", app);
            }
            if (r->hist[k].n < 255) r->hist[k].n++;
            snprintf(r->blame, sizeof r->blame, "%s", app);    // (the last blamed, and its count: `boot`)
            r->blame_n = r->hist[k].n;
            if (r->hist[k].n >= RECOVERY_BLAME_QUARANTINE) {
                int q = q_find(r, app);
                if (q < 0) for (int i = 0; i < RECOVERY_QMAX; i++) if (!r->q[i].id[0]) { q = i; break; }
                if (q >= 0) {
                    snprintf(r->q[q].id, sizeof r->q[q].id, "%s", app);
                    if (r->q[q].faults < 255 - r->hist[k].n) r->q[q].faults += r->hist[k].n;
                    *quarantined = r->q[q].id;
                }
                memset(&r->hist[k], 0, sizeof r->hist[k]);
                r->blame[0] = 0; r->blame_n = 0;
            }
        } else { r->blame[0] = 0; r->blame_n = 0; }
    }
    bool s = r->streak >= RECOVERY_STREAK_SAFE || r->safe_next;
    r->safe_next = 0;
    return s;
}

bool recovery_quarantined_in(const fig_sysrec_t *r, const char *id) { return q_find(r, id) >= 0; }

bool recovery_policy_healthy(fig_sysrec_t *r)
{
    if (!r->streak) return false;
    r->streak = 0;
    return true;
}
bool recovery_policy_apps_healthy(fig_sysrec_t *r)
{
    bool any = r->blame_n != 0;
    for (int i = 0; i < RECOVERY_QMAX; i++) any |= r->hist[i].id[0] != 0;
    memset(r->hist, 0, sizeof r->hist);
    r->blame[0] = 0; r->blame_n = 0;
    return any;
}

// The keys Reset app data keeps: the device's own settings and Wi-Fi. Everything else in the settings' namespace is
// an app's (nts.*, tmr.*, t48.*, …). A new system key belongs here, or that reset erases it. A product built with
// figOS that keeps settings of its own there (a server's address, an account) keeps them with recovery_product_key.
static const char *const SYSTEM_KEYS[] = { "ssid", "pass", "ssid.1", "pass.1", "ssid.2", "pass.2", "ssid.3", "pass.3", "name", "bright", "vol", "face",
    "face.app", "fc.col", "launcher", "scr.off", "pm", "pm.ps", "pm.listen", "tz", "place.lat", "place.lon",
    "place.name", "imu.axes", "seed", "pclk", "pio", "te", "fps", "dbg.grid", "tour.done", NULL };
// This weak definition keeps none; a product's own definition replaces it.
__attribute__((weak)) bool recovery_product_key(const char *key)
{
    (void)key;
    return false;
}
bool recovery_system_key(const char *key)
{
    for (int i = 0; SYSTEM_KEYS[i]; i++) if (!strcmp(SYSTEM_KEYS[i], key)) return true;
    return recovery_product_key(key);
}

// ----- the resets' steps -----

typedef struct { const char *part; const char *what; } step_t;      // part NULL: a step of keys
static const step_t NET_STEPS[] = { { NULL, "Wi-Fi" } };
static const step_t APP_STEPS[] = { { "storage", "apps' data" }, { NULL, "apps' settings" } };
static const step_t FACTORY_STEPS[] = { { "figstore", "messages waiting for computers" }, { "storage", "apps' data" },
    { "coredump", "the crash report" }, { "nvs_keys", "keys" }, { "nvs", "settings, Wi-Fi, pairings" } };
static const step_t *steps_of(fig_reset_t k, int *n)
{
    switch (k) {
    case FIG_RESET_NETWORK: *n = 1; return NET_STEPS;
    case FIG_RESET_APP_DATA: *n = 2; return APP_STEPS;
    case FIG_RESET_FACTORY: *n = 5; return FACTORY_STEPS;
    default: *n = 0; return NULL;
    }
}
int recovery_reset_steps(fig_reset_t kind) { int n; steps_of(kind, &n); return n; }

static void erase_app_key(const char *key, void *ctx)
{
    char (*keys)[16] = ctx;
    if (recovery_system_key(key)) return;
    for (int i = 0; i < 64; i++) if (!keys[i][0]) { snprintf(keys[i], 16, "%s", key); return; }
}

static int count_app_keys(void)
{
    char (*keys)[16] = heap_caps_calloc(64, 16, MALLOC_CAP_SPIRAM);
    if (!keys) return -1;
    settings_keys(erase_app_key, keys);
    int n = 0;
    while (n < 64 && keys[n][0]) n++;
    heap_caps_free(keys);
    return n;
}

/// A step of keys, every failure reported, then checked: the keys it removes read back gone. False: try again.
static bool key_step(fig_reset_t kind)
{
    if (kind == FIG_RESET_NETWORK) {
        bool ok = settings_set("ssid", NULL);
        if (rtc.cut_step == 1) { rtc.cut_step = 0; ESP_LOGW(TAG, "test: the power cut, mid-step"); esp_restart(); }
        ok = settings_set("pass", NULL) && ok;
        static const char *const MORE[] = { "ssid.1", "pass.1", "ssid.2", "pass.2", "ssid.3", "pass.3" };   // the other saved networks (core/net_saved.c)
        for (int i = 0; i < 6; i++) ok = settings_set(MORE[i], NULL) && ok;
        ok = settings_erase_namespace("nvs.net80211") && ok;     // ESP-IDF's Wi-Fi's own copy of the network
        char v[4];
        bool left = false;
        for (int i = 0; i < 6; i++) left = settings_get(MORE[i], v, sizeof v) || left;
        if (ok && (left || settings_get("ssid", v, sizeof v) || settings_get("pass", v, sizeof v) || settings_count_namespace("nvs.net80211") != 0)) {
            ESP_LOGE(TAG, "reset: Wi-Fi is still there after its erase");
            ok = false;
        }
        return ok;
    }
    char (*keys)[16] = heap_caps_calloc(64, 16, MALLOC_CAP_SPIRAM);
    if (!keys) return false;
    bool ok = true;
    for (int round = 0; round < 32 && ok; round++) {    // 64 at a time, until no app key is left
        memset(keys, 0, 64 * 16);
        settings_keys(erase_app_key, keys);
        if (!keys[0][0]) break;
        for (int i = 0; i < 64 && keys[i][0]; i++) {
            if (!settings_set(keys[i], NULL)) { ESP_LOGE(TAG, "reset: %s wasn't erased", keys[i]); ok = false; break; }
            esp_task_wdt_reset();                       // (an NVS commit a key: thousands can pass the watchdog's 3 s)
            if (rtc.cut_step == 2 && i == 0) { rtc.cut_step = 0; ESP_LOGW(TAG, "test: the power cut, mid-step"); esp_restart(); }
        }
    }
    heap_caps_free(keys);
    ok = settings_erase_apps() && ok;                   // each app's own namespace (fig_settings_*)
    if (ok && count_app_keys() != 0) { ESP_LOGE(TAG, "reset: apps' settings are still there after their erase"); ok = false; }
    return ok;
}

// ----- the boot -----

static const char *reason_words(int r)
{
#ifndef HOST
    switch (r) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "a restart";
    case ESP_RST_PANIC: return "a crash";
    case ESP_RST_INT_WDT: return "the interrupt watchdog";
    case ESP_RST_TASK_WDT: return "the watchdog";
    case ESP_RST_WDT: return "the RTC watchdog";
    case ESP_RST_BROWNOUT: return "low voltage (brownout)";
    case ESP_RST_USB: return "the USB port";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_EXT: return "the reset pin";
    default: return "an unknown reset";
    }
#else
    return r == 1 ? "a crash" : "power on";
#endif
}

#ifdef HOST
int host_boot_reason;                        // the scenario's `boot` line (host.c): 1 a crash
char host_boot_blame[24];
int host_boot_streak, host_boot_safe, host_boot_reset, host_boot_blame_n;
#endif

static const fig_app_t *app_by_ptr(const void *p)
{
    for (int i = 0; i < fig_app_count(); i++) if (fig_app_at(i) == p) return fig_app_at(i);
    return NULL;
}
static const char *name_of(const char *id)
{
    for (int i = 0; i < fig_app_count(); i++) if (!strcmp(fig_app_at(i)->id, id)) return fig_app_at(i)->name;
    return id;
}

/// The core dump of the crash this boot follows: true when it says the frame loop's task crashed (not in an interrupt).
/// Guarded across boots by the dump's identity in the system record: one being read when a boot died is toxic and
/// never read again (until another dump replaces it); one already read isn't believed again (the crash left none).
static bool dump_says_loop(char *task, size_t tn)
{
    cdinfo_src_t src;
    uint32_t len, crc;
    snprintf(task, tn, "?");
    if (!cdinfo_partition(&src) || !cdinfo_id(&src, &len, &crc)) { ESP_LOGW(TAG, "no core dump: the crash is the system's"); return false; }
    if (R.cd_toxic[0] == len && R.cd_toxic[1] == crc) { ESP_LOGW(TAG, "the core dump crashed its reader before: not read"); return false; }
    if (R.cd_reading[0] == len && R.cd_reading[1] == crc) {
        ESP_LOGW(TAG, "the last boot stopped while reading this core dump: not read again until another replaces it");
        R.cd_toxic[0] = len; R.cd_toxic[1] = crc;
        R.cd_reading[0] = R.cd_reading[1] = 0;
        return false;
    }
    if (R.cd_seen[0] == len && R.cd_seen[1] == crc) { ESP_LOGW(TAG, "the core dump is the one read before (the crash left none): unknown"); return false; }
    R.cd_reading[0] = len; R.cd_reading[1] = crc;
    if (!save()) {                                 // durable before the read, or no read: a crash in it must be known
        R.cd_reading[0] = R.cd_reading[1] = 0;
        ESP_LOGW(TAG, "the system record can't be written: the core dump isn't read (the crash is the system's)");
        return false;
    }
    char fw[65];
    cdinfo_fw_sha(fw);
    cdinfo_t cd;
    cdinfo_status_t st = cdinfo_parse(&src, fw, &cd);
    R.cd_reading[0] = R.cd_reading[1] = 0;
    R.cd_seen[0] = len; R.cd_seen[1] = crc;        // (saved with the boot's record)
    if (st != CDINFO_OK) {
        ESP_LOGW(TAG, "the core dump is %s: the crash is the system's", st == CDINFO_OTHER_FW ? "another firmware's" : "damaged or incomplete");
        return false;
    }
    snprintf(task, tn, "%s", cd.isr ? "(interrupt)" : cd.tcb == rtc.loop ? "main" : "(another task)");
    return !cd.isr && cd.tcb == rtc.loop;
}

static void cmd_crash(const char *a, const char *b);
static void cmd_safe(const char *a, const char *b);
static void cmd_reset(const char *a, const char *b);
static void cmd_boot(const char *a, const char *b);

void recovery_early(void)
{
    if (!G) G = heap_caps_calloc(1, sizeof *G, MALLOC_CAP_SPIRAM);
    if (!G) G = heap_caps_calloc(1, sizeof *G, MALLOC_CAP_DEFAULT);
    if (!G) { ESP_LOGE(TAG, "no memory for the system record"); return; }
    part_t p;
    haveRec = part_open("sysrec", &p) && rec_open(&RS, &p);
    if (haveRec) {
        fig_sysrec_t tmp = { 0 };
        int n = rec_read(&RS, &tmp, sizeof tmp);
        if (n > 0 && tmp.version == SYSREC_VERSION) R = tmp;   // (fields only appended: a shorter one reads as zeros)
        else R = (fig_sysrec_t){ .version = SYSREC_VERSION };
    } else {
        R = (fig_sysrec_t){ .version = SYSREC_VERSION };
        ESP_LOGW(TAG, "no sysrec partition (the old layout): no streak, quarantine or resets (figos-board migrate)");
    }
    bool rtcOk = rtc.magic == RTC_MAGIC && rtc.fw == fw_id();
    if (!rtcOk) rtc = (rtcrec_t){ .magic = RTC_MAGIC, .fw = fw_id() };

#ifndef HOST
    int reason = esp_reset_reason();
    bool fault = reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT || reason == ESP_RST_WDT;
#else
    int reason = host_boot_reason;
    bool fault = reason == 1;
    if (host_boot_streak) R.streak = (uint8_t)host_boot_streak;
    if (host_boot_safe) R.safe_next = 1;
    if (host_boot_reset) R.reset_kind = (uint8_t)host_boot_reset;
    if (host_boot_blame_n > 1) {                      // its earlier faults, in its history
        snprintf(R.hist[0].id, sizeof R.hist[0].id, "%s", host_boot_blame); R.hist[0].n = (uint8_t)(host_boot_blame_n - 1);
        if (R.streak < R.hist[0].n) R.streak = R.hist[0].n;
    }
#endif
    const char *blamed = "";
    char task[16] = "";
    if (fault) {
        const fig_app_t *app = rtcOk ? app_by_ptr(rtc.blame) : NULL;
#ifdef HOST
        app = NULL;
        for (int i = 0; i < fig_app_count(); i++) if (!strcmp(fig_app_at(i)->id, host_boot_blame)) app = fig_app_at(i);
#endif
#ifndef HOST
        // a panic is blamed only on the core dump's word: the crashed task the frame loop's (which the crashed boot left
        // in RTC memory), not an interrupt, in a dump that's whole, this firmware's and new (not the one read before).
        // Anything else: unknown, the system's. A task-watchdog reset needs no dump: the watchdog watches only the
        // frame loop's task (fig_run, from its first line), so it was stuck inside the blamed callback.
        if (reason == ESP_RST_PANIC && !dump_says_loop(task, sizeof task)) app = NULL;
#endif
#ifndef HOST
        if (reason == ESP_RST_INT_WDT || reason == ESP_RST_WDT) app = NULL;   // interrupts or the RTC: not an app's callback
#endif
        if (app) blamed = app->id;
        R.last_reason = (uint8_t)reason;
        snprintf(R.last_task, sizeof R.last_task, "%s", task);
    }
    const char *q = "";
    safe = recovery_policy_boot(&R, fault, blamed, &q);
    resetting = R.reset_kind != FIG_RESET_NONE;
    stuckReset = resetting && (R.streak >= 2 || R.reset_err);   // the reset crashes or failed: safe mode, its journal kept (retry/cancel)
    if (stuckReset) { resetting = false; safe = true; }
    else if (resetting) safe = false;
    rtc.blame = NULL;
#ifndef HOST
    rtc.loop = (uint32_t)(uintptr_t)xTaskGetCurrentTaskHandle();   // (fig_run: this is the frame loop's task)
#endif
    if (safe) rtc.crash_test = CT_NONE;                // a test's crash loop ends in safe mode
    if (fault || safe || q[0]) save();

    if (fault) snprintf(lastBoot, sizeof lastBoot, "%s%s%s", reason_words(reason), blamed[0] ? " in " : "", blamed[0] ? name_of(blamed) : "");
    else snprintf(lastBoot, sizeof lastBoot, "%s", reason_words(reason));
    if (q[0]) ESP_LOGW(TAG, "%s crashed %d times: turned off (quarantined)", q, RECOVERY_BLAME_QUARANTINE);
    if (stuckReset) snprintf(why, sizeof why, "A reset stopped with an error");
    else if (safe && R.streak >= RECOVERY_STREAK_SAFE) snprintf(why, sizeof why, "It restarted %d times after errors", R.streak);
    else if (safe) snprintf(why, sizeof why, "You asked for safe mode");
    ESP_LOGI(TAG, "boot: %s; fault streak %d%s%s%s; %d app%s turned off%s", lastBoot, R.streak, R.blame[0] ? ", blamed " : "",
             R.blame, R.blame[0] ? "" : "", recovery_quarantine_count(), recovery_quarantine_count() == 1 ? "" : "s",
             resetting ? "; a reset is under way" : safe ? "; SAFE MODE" : "");
    fig_console_add("crash", cmd_crash);
    fig_console_add("safe", cmd_safe);
    fig_console_add("reset", cmd_reset);
    fig_console_add("boot", cmd_boot);
    if (!safe && !resetting && rtc.crash_test == CT_BOOT) { ESP_LOGW(TAG, "test: a crash at boot"); abort(); }
}

bool fig_safe_mode(void) { return safe; }
bool fig_resetting(void) { return resetting; }
const char *recovery_why(void) { return G ? why : ""; }
const char *recovery_last_boot(void) { return G ? lastBoot : ""; }

// ----- the frame loop -----

static uint32_t eraseAt;                     // the running step's progress (bytes)
static int stepFails;                        // the running step's failures in a row
static bool healthyDone, appsHealthyDone;
static char resetError[96];                  // a reset stopped where its journal couldn't follow: the screen says it
// the console's requests (its own task), done on the frame loop: 1 safe on, 2 safe off, 10+k reset k, 20 unquarantine
static volatile int consoleReq;
static char consoleArg[RECOVERY_ID];
static volatile bool safeAsked;              // recovery_press: the gesture; recovery_poll restarts

const char *recovery_reset_error(void) { return resetError; }

/// The reset can't go on. With the journal written (the step kept, reset_err set) it restarts into safe mode, which
/// offers Retry and Cancel; when even that write fails it stops here, on the progress screen, nothing more erased.
static float reset_stop(const char *what, float at)
{
    ESP_LOGE(TAG, "reset stopped: %s", what);
    R.reset_err = 1;
    if (save()) { ESP_LOGW(TAG, "the reset's journal kept: safe mode offers to try again"); esp_restart(); }
    snprintf(resetError, sizeof resetError, "It stopped: %s. Restart it to try again.", what);
    resetting = false;                       // (no more steps this boot)
    return at;
}

/// Bytes [from, to) of a partition read back erased (every byte 0xFF), 4 KB at a time.
static bool erased(part_t *p, uint32_t from, uint32_t to)
{
    uint8_t *b = heap_caps_malloc(PART_SECTOR, MALLOC_CAP_SPIRAM);
    if (!b) return false;
    bool ok = true;
    for (uint32_t a = from; a < to && ok; a += PART_SECTOR) {
        uint32_t n = to - a < PART_SECTOR ? to - a : PART_SECTOR;
        ok = p->read(p->ctx, a, b, n);
        for (uint32_t i = 0; ok && i < n; i++) ok = b[i] == 0xff;
    }
    heap_caps_free(b);
    return ok;
}

/// The journal's completion, read back from flash (a fresh open of the system record) before the restart.
static bool completion_durable(void)
{
    part_t p;
    recstore_t r2 = { .scratch = NULL };
    fig_sysrec_t back = { 0 };
    if (!part_open("sysrec", &p) || !rec_open(&r2, &p)) return false;
    bool ok = rec_read(&r2, &back, sizeof back) > 0 && back.reset_kind == FIG_RESET_NONE && back.version == SYSREC_VERSION;
    heap_caps_free(r2.scratch);
    return ok;
}

float recovery_frame(double uptime)
{
    if (!G) return -1;
    recovery_poll();
    int req = consoleReq;
    if (req) {
        consoleReq = 0;
        if (req == 1 || req == 2) fig_restart_safe(req == 1);
        else if (req >= 10 && req < 20) { if (!fig_reset_start((fig_reset_t)(req - 10))) printf("@ERR reset: no system record\n"); }
        else if (req == 20) recovery_unquarantine(consoleArg);
    }
    if (!resetting) {
        if (resetError[0]) return 1;         // a stopped reset: its screen stays, nothing runs
        if (!safe && !healthyDone && uptime >= RECOVERY_HEALTHY_S) {
            healthyDone = true;
            if (recovery_policy_healthy(&R)) { save(); ESP_LOGI(TAG, "%d s up: the fault streak is cleared", RECOVERY_HEALTHY_S); }
        }
        if (!safe && !appsHealthyDone && uptime >= RECOVERY_APP_HEALTHY_S) {
            appsHealthyDone = true;
            if (recovery_policy_apps_healthy(&R)) { save(); ESP_LOGI(TAG, "an hour up: the apps' fault history is cleared"); }
        }
        return -1;
    }
    int n;
    const step_t *st = steps_of((fig_reset_t)R.reset_kind, &n);
    if (R.reset_step >= n) {                         // done: the record says so (read back), then a clean start
        bool factory = R.reset_kind == FIG_RESET_FACTORY;
        fig_sysrec_t was = R;                        // (its journal, kept if the end can't be written)
        if (factory) R = (fig_sysrec_t){ .version = SYSREC_VERSION };
        R.reset_kind = FIG_RESET_NONE; R.reset_step = 0; R.reset_err = 0;
        if (!save() || !completion_durable()) { R = was; return reset_stop("its end couldn't be written to the system record", 1); }
        if (factory) {                               // nothing of before in RAM that a restart keeps: the log's tail, the blame
            logring_wipe();
            rtc = (rtcrec_t){ .magic = RTC_MAGIC, .fw = fw_id() };
        }
        ESP_LOGI(TAG, "reset done");
        esp_restart();
    }
    const step_t *s = &st[R.reset_step];
    bool done = true;
    float within = 0;
    if (s->part) {
        part_t p;
        if (!part_open(s->part, &p)) {                   // (a partition it must erase isn't there: never a silent pass)
            char w[64]; snprintf(w, sizeof w, "%s has no partition", s->what);
            return reset_stop(w, (float)R.reset_step / (float)n);
        }
        {
            uint32_t size = p.size;
            if (!strcmp(s->part, "nvs")) settings_close();       // NVS let go before its partition is erased
            if (eraseAt == 0) ESP_LOGI(TAG, "reset: erasing %s (%s, %lu KB)", s->what, s->part, (unsigned long)(size / 1024));
            uint32_t to = eraseAt + 0x10000 > size ? size : eraseAt + 0x10000;
            // a block at a time, checked erased before the journal moves past it; one that won't erase stops the reset
            if (!part_erase_range(s->part, eraseAt, to, NULL) || !erased(&p, eraseAt, to)) {
                ESP_LOGE(TAG, "reset: erasing %s at %lu failed (%d)", s->part, (unsigned long)eraseAt, ++stepFails);
                if (stepFails < 5) return ((float)R.reset_step) / (float)n;   // again next frame, the same block
                stepFails = 0;
                char w[64]; snprintf(w, sizeof w, "%s didn't erase", s->what);
                return reset_stop(w, (float)R.reset_step / (float)n);
            }
            stepFails = 0;
            eraseAt = to;
            done = eraseAt >= size;
            within = size ? (float)eraseAt / (float)size : 1;
            if (rtc.cut_step == R.reset_step + 1 && eraseAt >= size / 2) {
                rtc.cut_step = 0;
                ESP_LOGW(TAG, "test: the power cut, mid-step (%s at %lu of %lu)", s->part, (unsigned long)eraseAt, (unsigned long)size);
                esp_restart();
            }
        }
    } else {
        ESP_LOGI(TAG, "reset: %s", s->what);
        if (!key_step((fig_reset_t)R.reset_kind)) {
            if (++stepFails < 3) return ((float)R.reset_step) / (float)n;
            stepFails = 0;
            char w[64]; snprintf(w, sizeof w, "%s couldn't be erased", s->what);
            return reset_stop(w, (float)R.reset_step / (float)n);
        }
        stepFails = 0;
    }
    if (done) {
        R.reset_step++; eraseAt = 0; within = 0;
        if (!save()) { R.reset_step--; return reset_stop("the system record couldn't be written", (float)R.reset_step / (float)n); }
    }
    return ((float)R.reset_step + within) / (float)n;
}

// ----- quarantine -----

bool recovery_quarantined(const char *id) { return G && q_find(&R, id) >= 0; }
int recovery_quarantine_count(void) { if (!G) return 0; int n = 0; for (int i = 0; i < RECOVERY_QMAX; i++) n += R.q[i].id[0] != 0; return n; }
const char *recovery_quarantine_at(int i)
{
    for (int k = 0; k < RECOVERY_QMAX; k++) if (R.q[k].id[0] && i-- == 0) return R.q[k].id;
    return NULL;
}
void recovery_unquarantine(const char *id)
{
    if (!G) return;
    int k = q_find(&R, id);
    if (k < 0) return;
    memset(&R.q[k], 0, sizeof R.q[k]);
    int h = h_find(&R, id);                          // (an explicit recovery: its history starts again)
    if (h >= 0) memset(&R.hist[h], 0, sizeof R.hist[h]);
    save();
    ESP_LOGI(TAG, "%s turned back on (it starts at the next boot)", id);
}

// ----- restarts and resets -----

void fig_restart_safe(bool on)
{
    if (!G) esp_restart();
    if (on) R.safe_next = 1;
    else { R.safe_next = 0; R.streak = 0; R.blame_n = 0; R.blame[0] = 0; }
    save();
    ESP_LOGI(TAG, "restart %s safe mode", on ? "into" : "out of");
    esp_restart();
}

bool fig_reset_start(fig_reset_t kind)
{
    if (!G) return false;
    R.reset_kind = (uint8_t)kind; R.reset_step = 0; R.reset_err = 0;
    R.streak = 0; R.blame_n = 0; R.blame[0] = 0;       // (only a fault during the reset counts against it from here)
    if (!save()) {
        R.reset_kind = FIG_RESET_NONE;
        ESP_LOGE(TAG, "no system record: the reset can't be journaled, so it isn't started (figos-board migrate)");
        return false;
    }
    ESP_LOGW(TAG, "reset %d: restarting to run it", kind);
    esp_restart();
    return true;
}

bool recovery_reset_pending(void) { return stuckReset; }
void recovery_reset_resolve(bool retry)
{
    if (!retry) { R.reset_kind = FIG_RESET_NONE; R.reset_step = 0; }
    R.reset_err = 0;
    R.streak = 0; R.blame_n = 0; R.blame[0] = 0;
    save();
    ESP_LOGW(TAG, "the unfinished reset: %s", retry ? "tried again" : "cancelled");
    esp_restart();
}

static double presses[5];
static int npress;
static bool inWindow;                        // recovery_window runs: its presses count whatever the uptime
void recovery_press(double uptime)
{
    if ((uptime > 13 && !inWindow) || safe || resetting) return;
    memmove(presses, presses + 1, sizeof presses - sizeof presses[0]);
    presses[4] = uptime;
    if (++npress >= 5 && presses[4] - presses[0] <= 3 && (presses[0] <= 10 || inWindow)) safeAsked = true;
}
void recovery_poll(void) { if (safeAsked) { safeAsked = false; ESP_LOGW(TAG, "safe mode asked for by hand"); fig_restart_safe(true); } }

void recovery_window(double (*uptime)(void), bool (*bottom)(void))
{
    if (!G || safe || resetting) return;
    // after a boot that ended in a fault: 2 s for the gesture before any app runs; and while presses are coming (one
    // in the last 3 s), until they've had their 3 s
    double t = uptime(), until = R.streak ? t + 2.0 : t;
    if (npress && presses[4] > t - 3) until = until > presses[4] + 3 ? until : presses[4] + 3;
    inWindow = true;
    if (until > t) ESP_LOGI(TAG, "waiting %.1f s before the apps start (the bottom button 5 times: safe mode)", until - t);
    bool was = bottom && bottom();
    while ((t = uptime()) < until) {
        bool on = bottom && bottom();                // (NULL: another task counts the presses)
        if (on && !was) recovery_press(t);
        if (npress && npress < 5 && presses[4] + 3 > until) until = presses[4] + 3;
        was = on;
        recovery_poll();
        esp_task_wdt_reset();
#ifndef HOST
        vTaskDelay(pdMS_TO_TICKS(15));
#else
        break;
#endif
    }
    inWindow = false;
    recovery_poll();
}

void recovery_settings_failed(const char *w)
{
    if (!G) return;
    if (resetting && R.reset_kind == FIG_RESET_FACTORY) return;   // (it erases the settings' partition itself)
    if (resetting) { resetting = false; stuckReset = true; }       // a reset of keys can't run on them: safe mode, kept
    safe = true;
    snprintf(why, sizeof why, "%s", w);
    rtc.crash_test = CT_NONE;
    ESP_LOGE(TAG, "%s: SAFE MODE (the settings' partition is kept as it is; a factory reset erases it)", w);
}

// ----- the console -----

static void cmd_crash(const char *a, const char *b)
{
    if (!a) { printf("@ERR crash panic|boot|irq|freeze|app ID [hang] [start]|off\n"); return; }
    if (!strcmp(a, "panic")) { printf("@OK crash panic\n"); fflush(stdout); abort(); }
    if (!strcmp(a, "off")) { rtc.crash_test = CT_NONE; rtc.crash_start = 0; printf("@OK crash off\n"); return; }
    if (!strcmp(a, "freeze")) {                    // the next boot stops dead right after the PMU guard
        rtc.crash_test = CT_FREEZE;
        printf("@OK crash freeze (restarting, then use the hardware reset or power control)\n"); fflush(stdout); esp_restart();
    }
    if (!strcmp(a, "irq")) {                       // interrupts off and a spin: the interrupt watchdog's reset
        printf("@OK crash irq\n"); fflush(stdout); rtc.crash_test = CT_NONE;
#ifndef HOST
        portDISABLE_INTERRUPTS();
#endif
        for (volatile int i = 1; i;) {}
    }
    if (!strcmp(a, "boot")) { rtc.crash_test = CT_BOOT; printf("@OK crash boot (every boot until safe mode)\n"); fflush(stdout); abort(); }
    if (!strcmp(a, "app") && b) {
        char id[RECOVERY_ID]; int k = 0;
        while (b[k] && b[k] != ' ' && k < RECOVERY_ID - 1) { id[k] = b[k]; k++; }
        id[k] = 0;
        rtc.crash_app = hash_id(id);
        rtc.crash_test = strstr(b, "hang") ? CT_APP_HANG : CT_APP_PANIC;
        rtc.crash_start = strstr(b, "start") != NULL;
        printf("@OK crash app %s (%s, inside its %s, every boot it runs)\n", id, rtc.crash_test == CT_APP_HANG ? "a hang" : "a panic",
               rtc.crash_start ? "on_start" : "callbacks");
        return;
    }
    printf("@ERR crash panic|boot|irq|freeze|app ID [hang] [start]|off\n");
}

/// fig_run, right after the PMU guard: the console's `crash freeze` test (a boot that stops dead, no watchdog).
void recovery_freeze_test(void)
{
    if (rtc.magic != RTC_MAGIC || rtc.crash_test != CT_FREEZE) return;
    rtc.crash_test = CT_NONE;                      // (once: a reset gets out of it)
    ESP_LOGW(TAG, "test: frozen at boot, use the hardware reset or power control");
#ifndef HOST
    esp_task_wdt_delete(NULL);
    for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
#endif
}

/// os.c, inside each app's blamed region (in_start: its on_start): the console's crash test for that app.
void recovery_crash_hook(const fig_app_t *app, bool in_start)
{
    if (rtc.crash_test != CT_APP_PANIC && rtc.crash_test != CT_APP_HANG) return;
    if (rtc.crash_start && !in_start) return;
    if (hash_id(app->id) != rtc.crash_app) return;
    ESP_LOGW(TAG, "test: %s crashes (%s)", app->id, rtc.crash_test == CT_APP_HANG ? "a hang" : "a panic");
    if (rtc.crash_test == CT_APP_HANG) for (volatile int i = 1; i;) {}          // the watchdog's, after 3 s
    abort();
}

static void cmd_safe(const char *a, const char *b)
{
    printf("@OK safe %s\n", a && !strcmp(a, "off") ? "off" : "on");
    consoleReq = a && !strcmp(a, "off") ? 2 : 1;
}

static void cmd_reset(const char *a, const char *b)
{
    fig_reset_t k = !a ? FIG_RESET_NONE : !strcmp(a, "network") ? FIG_RESET_NETWORK : !strcmp(a, "appdata") ? FIG_RESET_APP_DATA
                  : !strcmp(a, "factory") ? FIG_RESET_FACTORY : FIG_RESET_NONE;
    if (!k) { printf("@ERR reset network|appdata|factory [cut STEP]\n"); return; }
    if (b && !strncmp(b, "cut ", 4)) rtc.cut_step = (uint8_t)atoi(b + 4);
    printf("@OK reset %s%s\n", a, rtc.cut_step ? " (a cut in the middle of a step)" : "");
    consoleReq = 10 + (int)k;
}

static void cmd_boot(const char *a, const char *b)
{
    if (!G) { printf("@ERR boot: no record\n"); return; }
    printf("@BOOT last %s; streak %d; blame %s x%d; faults %u; last fault: reason %d app %s task %s; safe %d; reset %d step %d; record %s (seq %lu)\n",
           lastBoot, R.streak, R.blame[0] ? R.blame : "-", R.blame_n, R.faults, R.last_reason, R.last_app[0] ? R.last_app : "-",
           R.last_task[0] ? R.last_task : "-", safe, R.reset_kind, R.reset_step, haveRec ? "yes" : "no", (unsigned long)RS.seq);
    for (int i = 0; i < RECOVERY_QMAX; i++) if (R.q[i].id[0]) printf("@BOOT quarantined %s (%d faults)\n", R.q[i].id, R.q[i].faults);
    for (int i = 0; i < RECOVERY_QMAX; i++) if (R.hist[i].id[0]) printf("@BOOT history %s: %d fault%s\n", R.hist[i].id, R.hist[i].n, R.hist[i].n == 1 ? "" : "s");
    printf("@BOOT core dump: last read %08lx/%lu, toxic %08lx/%lu\n", (unsigned long)R.cd_seen[1], (unsigned long)R.cd_seen[0],
           (unsigned long)R.cd_toxic[1], (unsigned long)R.cd_toxic[0]);
    if (a && !strcmp(a, "unq") && b) { snprintf(consoleArg, sizeof consoleArg, "%s", b); consoleReq = 20; printf("@OK boot unq %s\n", b); }
}
