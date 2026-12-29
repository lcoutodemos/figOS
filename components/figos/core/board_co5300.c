// The shared 466 px panel and input path. Each board supplies its own wiring and vendor commands.
#include "board_co5300.h"
#include "fig_os.h"
#include "board.h"
#include "esp_system.h"
#include "gfx.h"
#include "esp_check.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "driver/spi_master.h"
#include "settings.h"
#include "console.h"
#include "qspi_io.h"
#include <string.h>
#include <math.h>
#include "esp_timer.h"
#include <stdlib.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "board";
static esp_lcd_panel_handle_t panel;
static esp_lcd_panel_io_handle_t io;
static bool ownIo;                         // io is qspi_io.c's (not ESP-IDF's: setting "pio" "idf")

static const round_board_t *cfg;
#define TE_GPIO (cfg->te)
int board_pclk_mhz;

// ----- the tearing-effect line -----

static volatile int64_t te_t, te_prev_t;
static volatile uint32_t te_n;
static volatile int te_period;
static volatile TaskHandle_t te_waiter;    // the task waiting on edges (the frame loop): woken by a task notification
static bool te_ready;

static IRAM_ATTR void te_isr(void *arg)
{
    int64_t t = esp_timer_get_time();
    int d = (int)(t - te_t);
    if (te_n && d > 12000 && d < 25000) te_period = te_period ? (te_period * 15 + d) / 16 : d;
    te_prev_t = te_t; te_t = t; te_n++;
    TaskHandle_t w = te_waiter;
    if (w) {
        BaseType_t hp = pdFALSE;
        vTaskNotifyGiveFromISR(w, &hp);
        if (hp) portYIELD_FROM_ISR();
    }
}

// The TE edge can come through ESP-IDF's GPIO ISR service (a handler table for every pin: ~0.5 KB of internal RAM) or
// through one raw GPIO interrupt (TE_RAW_ISR). The raw handler must clear every pending GPIO status bit of its core, not
// only GPIO 13's: the touch driver configures GPIO 11 (touch INT) with a falling-edge interrupt and no handler, and a
// bit left set re-enters the handler for ever (the interrupt watchdog then resets the board in a loop: performance.md,
// open item 2). It also turns GPIO 11's interrupt off once the touch is set up (board_init), since nothing reads it.
#ifndef TE_RAW_ISR
#define TE_RAW_ISR 0
#endif
#if TE_RAW_ISR
#include "hal/gpio_ll.h"
#include "soc/gpio_struct.h"
static gpio_num_t raw_te;    // the ISR cannot read cfg in flash while the cache is off
static intr_handle_t te_intr;
static IRAM_ATTR void te_raw_isr(void *arg)
{
    uint32_t core = xPortGetCoreID(), lo = 0, hi = 0;
    gpio_ll_get_intr_status(&GPIO, core, &lo);
    gpio_ll_get_intr_status_high(&GPIO, core, &hi);
    if (lo) gpio_ll_clear_intr_status(&GPIO, lo);            // every source of this core, whoever enabled it
    if (hi) gpio_ll_clear_intr_status_high(&GPIO, hi);
    if ((((uint64_t)hi << 32) | lo) & BIT64(raw_te)) te_isr(NULL);
}
#endif

static void te_init(void)
{
    gpio_config_t g = { .pin_bit_mask = BIT64(TE_GPIO), .mode = GPIO_MODE_INPUT, .intr_type = GPIO_INTR_POSEDGE };
#if TE_RAW_ISR
    raw_te = TE_GPIO;
    g.intr_type = GPIO_INTR_DISABLE;                         // enabled below, once the handler is in
    gpio_config(&g);
    esp_err_t e = gpio_isr_register(te_raw_isr, NULL, ESP_INTR_FLAG_IRAM, &te_intr);   // (on core 1, where board_init runs)
    if (e != ESP_OK) { ESP_LOGW(TAG, "no GPIO interrupt: %s", esp_err_to_name(e)); return; }
    gpio_set_intr_type(TE_GPIO, GPIO_INTR_POSEDGE);
    gpio_intr_enable(TE_GPIO);
#else
    gpio_config(&g);
    esp_err_t e = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);   // (on core 1, where board_init runs)
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) { ESP_LOGW(TAG, "no GPIO interrupts: %s", esp_err_to_name(e)); return; }
    if (gpio_isr_handler_add(TE_GPIO, te_isr, NULL) != ESP_OK) return;
#endif
    te_ready = true;
}

// ----- the wake sources while the screen is off (pm.c's wait) -----
// Both keys and the active-low touch interrupt use the GPIO ISR service.
// Each is armed as a level interrupt and a light-sleep wake source while the frame loop
// waits; its handler turns its own interrupt off (a level stays active while the button is held), and the loop polls
// until it's back at rest. Not with TE_RAW_ISR (no ISR service): the loop polls every 30 ms instead.
#if !TE_RAW_ISR
#include "hal/gpio_ll.h"
#include "soc/gpio_struct.h"
#include "esp_sleep.h"
#define WAKE (cfg->wake)
#define NWAKE (int)(sizeof WAKE / sizeof WAKE[0])
static bool wakeReady;
extern void pm__input_isr(void);
static void IRAM_ATTR wake_isr(void *arg)
{
    gpio_ll_intr_disable(&GPIO, (uint32_t)(uintptr_t)arg);        // a level: off until the loop arms it again
    pm__input_isr();
}
static void wake_init(void)
{
    if (!te_ready) return;                                       // no ISR service
    for (int i = 0; i < NWAKE; i++) {
        gpio_intr_disable(WAKE[i].pin);                          // (the touch driver left GPIO 11 a falling-edge interrupt)
        if (gpio_isr_handler_add(WAKE[i].pin, wake_isr, (void *)(uintptr_t)WAKE[i].pin) != ESP_OK) return;
    }
    // Light sleep isolates every pin that isn't a wake source (ESP-IDF's CONFIG_ESP_SLEEP_GPIO_RESET_WORKAROUND, on by
    // default on the S3: inputs off, outputs and pulls released). These keep their state through it: the panel's and the touch chip's
    // resets, the panel's QSPI lines and TE, the I2C bus, the amplifier's enable and the I2S lines.
    for (int i = 0; i < cfg->nkeep; i++) gpio_sleep_sel_dis(cfg->keep[i]);
    wakeReady = true;
}
#else
static void wake_init(void) {}
#endif

static bool injecting(void);
int board_wake_arm(void)
{
    int active = injecting() ? 1 : 0;                            // console input being played: polled
#if !TE_RAW_ISR
    if (!wakeReady) return active + 1;
    for (int i = 0; i < NWAKE; i++) {
        if (gpio_get_level(WAKE[i].pin) == WAKE[i].active) { active++; continue; }
        // (if it went active since the read, the level interrupt fires as soon as it's enabled: nothing is missed)
        gpio_wakeup_enable(WAKE[i].pin, WAKE[i].active ? GPIO_INTR_HIGH_LEVEL : GPIO_INTR_LOW_LEVEL);
        gpio_intr_enable(WAKE[i].pin);
    }
    return active;
#else
    return active + 1;
#endif
}

void board_wake_disarm(void)
{
#if !TE_RAW_ISR
    if (!wakeReady) return;
    for (int i = 0; i < NWAKE; i++) { gpio_intr_disable(WAKE[i].pin); gpio_wakeup_disable(WAKE[i].pin); }
#endif
}

uint32_t board_te_count(int64_t *t_rise)
{
    uint32_t n;
    int64_t t;
    do { n = te_n; t = te_t; } while (n != te_n);
    if (t_rise) *t_rise = t;
    return n;
}

bool board_te_wait(int waiter, uint32_t n, int timeout_ms)
{
    (void)waiter;                                       // one waiter: the frame loop
    if (!te_ready) return false;
    if (!te_waiter) te_waiter = xTaskGetCurrentTaskHandle();
    int64_t until = esp_timer_get_time() + timeout_ms * 1000LL;
    while ((int32_t)(te_n - n) < 0) {
        int64_t left = until - esp_timer_get_time();
        if (left <= 0) return false;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(left / 1000 + 1));
    }
    return true;
}

int board_te_period_us(void) { return te_period; }

static void cmd_drag(const char *a, const char *b);
static void cmd_tap(const char *a, const char *b);
static void cmd_in(const char *a, const char *b);

void round_input_init(void)
{
    wake_init();
    fig_console_add("drag", cmd_drag);
    fig_console_add("tap", cmd_tap);
    fig_console_add("in", cmd_in);
    extern void perf_register(void);
    perf_register();
}

void round_display_init(const round_board_t *config)
{
    cfg = config;
    char v[8] = "";
    board_pclk_mhz = settings_get("pclk", v, sizeof v) ? atoi(v) : cfg->mhz;
    if (board_pclk_mhz < 10 || board_pclk_mhz > 80) board_pclk_mhz = cfg->mhz;
    const spi_bus_config_t bus = CO5300_PANEL_BUS_QSPI_CONFIG(cfg->clk, cfg->data[0], cfg->data[1],
                                                              cfg->data[2], cfg->data[3], FIG_W * 8 * 2);
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    esp_lcd_panel_io_spi_config_t ioc = CO5300_PANEL_IO_QSPI_CONFIG(cfg->cs, NULL, NULL);
    ioc.pclk_hz = board_pclk_mhz * 1000 * 1000;
    ioc.trans_queue_depth = 10;
    co5300_vendor_config_t vc = { .init_cmds = cfg->init, .init_cmds_size = cfg->ninit,
                                  .flags = { .use_qspi_interface = 1 } };
    // the panel IO: qspi_io.c (the bus held, one polled transaction a command) unless the setting "pio" is "idf"
    // (ESP-IDF's) or "queue" (qspi_io queued), for measuring
    char pio[8] = "";
    settings_get("pio", pio, sizeof pio);
    if (!strcmp(pio, "idf")) ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &ioc, &io));
    else { ESP_ERROR_CHECK(qspi_io_new(SPI2_HOST, cfg->cs, ioc.pclk_hz, !strcmp(pio, "queue"), &io)); ownIo = true; }
    ESP_LOGI(TAG, "panel IO: %s", pio[0] ? pio : "polled, short commands direct");
    const esp_lcd_panel_dev_config_t pc = { .reset_gpio_num = cfg->rst, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
                                            .bits_per_pixel = 16, .vendor_config = &vc };
    ESP_ERROR_CHECK(esp_lcd_new_panel_co5300(io, &pc, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel, 0x06, 0));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));
    if (strcmp(pio, "idf") && strcmp(pio, "queue") && strcmp(pio, "polled")) qspi_io_direct(io, true);   // "polled": without
    ESP_LOGI(TAG, "panel QSPI at %d MHz", board_pclk_mhz);
    te_init();
}

esp_lcd_panel_handle_t board_lcd(void) { return panel; }
void board_lcd_sync(void) { esp_lcd_panel_io_tx_param(io, (0x02 << 24) | (0x00 << 8), NULL, 0); }   // a QSPI NOP
int board_knob_take(void) { return 0; }
bool board_knob_pressed(void) { return false; }
int board_led_count(void) { return 0; }
void board_leds(const uint8_t *rgb, int n) { (void)rgb; (void)n; }
esp_lcd_panel_io_handle_t board_lcd_io(void) { return io; }

void board_brightness(int pct)
{
    uint8_t level = pct < 0 ? 0 : pct > 100 ? 255 : pct * 255 / 100;
    esp_lcd_panel_io_tx_param(io, (0x02 << 24) | (0x51 << 8), &level, 1);   // CO5300 "write display brightness"
}

void board_screen(bool on)
{
    // plain SLPIN/SLPOUT: the driver's own sleep also enters deep standby, whose wake pulses the reset line it
    // shares with touch (Muse SDK). Asleep, the SPI bus is let go (holding it holds the APB clock: no light sleep) and
    // the TE line's interrupt is off (no refresh edges to wake the frame loop for).
    if (on && ownIo) qspi_io_hold(io, true);
    esp_lcd_panel_io_tx_param(io, (0x02 << 24) | ((on ? 0x11 : 0x10) << 8), NULL, 0);
    if (!on && ownIo) qspi_io_hold(io, false);
    if (te_ready) { if (on) gpio_intr_enable(TE_GPIO); else gpio_intr_disable(TE_GPIO); }
}

// Input played from the console (the developer kit's board driver: `bin/figos dev --target board …`; real input is
// untouched and wins nothing over it). Panel pixels, seconds. The vocabulary is the simulator's (tools/host):
//   in tap X Y [S]             a finger for S (0.1)          in hold X Y [S]     the same, 1 s by default
//   in drag X0 Y0 X1 Y1 S      a finger moving, resting 50 ms at the end, then lifted
//   in swipe up|down|left|right|back                        across the middle in 0.25 s (back: from the left edge)
//   in down X Y, in move X Y, in up                         a finger by hand
//   in button top|bottom down|up|press|hold|double          press 80 ms; hold 800 ms; double: two presses 120 ms apart
// The old "tap x y" and "drag x0 y0 x1 y1 secs" stay (perf measurements use them).
static volatile int64_t inj_t0, inj_us;
static volatile int inj_xy[4];
static volatile bool inj_held;                // in down/move: the finger stays until in up
static volatile bool inj_wait;                // a gesture queued: its clock starts at the frame that first reads it
static void inj_touch(int x0, int y0, int x1, int y1, float secs)
{
    inj_held = false;
    inj_xy[0] = x0; inj_xy[1] = y0; inj_xy[2] = x1; inj_xy[3] = y1;
    inj_us = (int64_t)(secs * 1e6f); inj_t0 = 0; inj_wait = true;
}
static void cmd_drag(const char *a, const char *b)
{
    int x0, y0, x1, y1; float secs = 0.3f;
    if (!a || !b || sscanf(b, "%d %d %d %f", &y0, &x1, &y1, &secs) < 3) { printf("@ERR drag x0 y0 x1 y1 [secs]\n"); return; }
    x0 = atoi(a);
    inj_touch(x0, y0, x1, y1, secs);
    printf("@OK drag\n");
}
static void cmd_tap(const char *a, const char *b)
{
    if (!a || !b) { printf("@ERR tap x y\n"); return; }
    inj_touch(atoi(a), atoi(b), atoi(a), atoi(b), 0.06f);
    printf("@OK tap\n");
}

// buttons: up to three scripted presses each (start, end in us)
static volatile int64_t btn_iv[2][3][2];
static bool inj_button(int b)
{
    int64_t t = esp_timer_get_time();
    for (int i = 0; i < 3; i++) if (btn_iv[b][i][1] && t >= btn_iv[b][i][0] && t < btn_iv[b][i][1]) return true;
    return false;
}
static volatile bool btn_down[2];             // in button X down: held until in button X up

/// Console input queued or being played (the frame loop polls rather than waits for a line to go active).
static bool injecting(void)
{
    if (inj_held || inj_wait || inj_t0 || btn_down[0] || btn_down[1]) return true;
    int64_t t = esp_timer_get_time();
    for (int b = 0; b < 2; b++) for (int i = 0; i < 3; i++) if (btn_iv[b][i][1] && t < btn_iv[b][i][1]) return true;
    return false;
}

/// Coordinates to the panel (0…465) and seconds to 0…60; false for anything not finite.
static bool in_ok(float *f, int n, int secs_at)
{
    for (int i = 0; i < n; i++) {
        if (!isfinite(f[i])) return false;
        float hi = i == secs_at ? 60 : FIG_W - 1;
        if (f[i] < 0) f[i] = 0;
        if (f[i] > hi) f[i] = hi;
    }
    return true;
}

static void cmd_in(const char *a, const char *rest)
{
    char w[4][16] = { "", "", "", "" };
    float f[5] = { 0 };
    const char *r = rest ? rest : "";
    if (!a) { printf("@ERR in tap|hold|drag|swipe|down|move|up|button …\n"); return; }
    if (!strcmp(a, "tap") || !strcmp(a, "hold")) {
        int n = sscanf(r, "%f %f %f", &f[0], &f[1], &f[2]);
        if (n < 2 || !in_ok(f, n, 2)) { printf("@ERR in %s X Y [S]\n", a); return; }
        inj_touch((int)f[0], (int)f[1], (int)f[0], (int)f[1], n == 3 ? f[2] : a[0] == 't' ? 0.1f : 1.0f);
    } else if (!strcmp(a, "drag")) {
        if (sscanf(r, "%f %f %f %f %f", &f[0], &f[1], &f[2], &f[3], &f[4]) != 5 || !in_ok(f, 5, 4)) { printf("@ERR in drag X0 Y0 X1 Y1 S\n"); return; }
        inj_touch((int)f[0], (int)f[1], (int)f[2], (int)f[3], f[4]);
    } else if (!strcmp(a, "swipe")) {
        static const struct { const char *d; int x0, y0, x1, y1; } S[] = {
            { "up", 233, 380, 233, 100 }, { "down", 233, 100, 233, 380 }, { "left", 380, 233, 100, 233 },
            { "right", 100, 233, 380, 233 }, { "back", 12, 233, 400, 233 } };
        sscanf(r, "%15s", w[0]);
        int k = -1;
        for (int i = 0; i < 5; i++) if (!strcmp(w[0], S[i].d)) k = i;
        if (k < 0) { printf("@ERR in swipe up|down|left|right|back\n"); return; }
        inj_touch(S[k].x0, S[k].y0, S[k].x1, S[k].y1, 0.25f);
    } else if (!strcmp(a, "down") || !strcmp(a, "move")) {
        if (sscanf(r, "%f %f", &f[0], &f[1]) != 2 || !in_ok(f, 2, -1)) { printf("@ERR in %s X Y\n", a); return; }
        inj_xy[0] = inj_xy[2] = (int)f[0]; inj_xy[1] = inj_xy[3] = (int)f[1];
        inj_held = true; inj_wait = false; inj_t0 = esp_timer_get_time(); inj_us = 0;
    } else if (!strcmp(a, "up")) {
        inj_held = false; inj_t0 = 0; inj_wait = false;
    } else if (!strcmp(a, "button")) {
        sscanf(r, "%15s %15s", w[0], w[1]);
        int b = !strcmp(w[0], "top") ? 0 : !strcmp(w[0], "bottom") ? 1 : -1;
        if (b < 0 || !w[1][0]) { printf("@ERR in button top|bottom down|up|press|hold|double\n"); return; }
        int64_t t = esp_timer_get_time() + 20000;
        memset((void *)btn_iv[b], 0, sizeof btn_iv[b]);
        if (!strcmp(w[1], "down")) btn_down[b] = true;
        else if (!strcmp(w[1], "up")) btn_down[b] = false;
        else if (!strcmp(w[1], "press")) { btn_iv[b][0][0] = t; btn_iv[b][0][1] = t + 80000; }
        else if (!strcmp(w[1], "hold")) { btn_iv[b][0][0] = t; btn_iv[b][0][1] = t + 800000; }
        else if (!strcmp(w[1], "double")) { btn_iv[b][0][0] = t; btn_iv[b][0][1] = t + 80000; btn_iv[b][1][0] = t + 200000; btn_iv[b][1][1] = t + 280000; }
        else { printf("@ERR in button top|bottom down|up|press|hold|double\n"); return; }
    } else { printf("@ERR in: unknown %s\n", a); return; }
    printf("@OK in %s\n", a);
}

bool board_touch(int *x, int *y)
{
    if (inj_held) { *x = inj_xy[0]; *y = inj_xy[1]; return true; }
    // a queued gesture starts where the frame loop first sees it, so its first sample is its start point (it used to
    // start when the command arrived: on a slow frame the first sample was already part-way and a swipe fell short)
    if (inj_wait) { inj_wait = false; inj_t0 = esp_timer_get_time(); *x = inj_xy[0]; *y = inj_xy[1]; return true; }
    if (inj_t0) {
        int64_t t = esp_timer_get_time() - inj_t0;
        bool moves = inj_xy[0] != inj_xy[2] || inj_xy[1] != inj_xy[3];
        // a tap or hold rests 50 ms at the end; a swipe lifts while moving, as a finger does (its fling counts)
        if (t <= inj_us + (moves ? 0 : 50000)) {
            float k = inj_us ? (float)(t < inj_us ? t : inj_us) / inj_us : 1;
            *x = inj_xy[0] + (int)((inj_xy[2] - inj_xy[0]) * k); *y = inj_xy[1] + (int)((inj_xy[3] - inj_xy[1]) * k);
            return true;
        }
        inj_t0 = 0;
        return false;
    }
    return board_touch_read(x, y);
}

bool round_button_injected(int b) { return btn_down[b] || inj_button(b); }
