// LILYGO T-Encoder Pro (ESP32-S3R8): 390 px QSPI AMOLED, touch, quadrature encoder and GPIO0 click.
// Hardware references and bring-up checks: docs/t-encoder-pro.md. No vendor Arduino code is linked.
#include "fig_os.h"
#include "board.h"
#include "settings.h"
#include "console.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/pulse_cnt.h"
#include "driver/spi_master.h"
#include "esp_lcd_co5300.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "hal/gpio_ll.h"
#include "soc/gpio_struct.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PIN_ENABLE GPIO_NUM_3
#define PIN_SCLK GPIO_NUM_12
#define PIN_D0 GPIO_NUM_11
#define PIN_D1 GPIO_NUM_13
#define PIN_D2 GPIO_NUM_7
#define PIN_D3 GPIO_NUM_14
#define PIN_CS GPIO_NUM_10
#define PIN_RST GPIO_NUM_4
#define PIN_SDA GPIO_NUM_5
#define PIN_SCL GPIO_NUM_6
#define PIN_TP_RST GPIO_NUM_8
#define PIN_TP_INT GPIO_NUM_9
#define PIN_KNOB_A GPIO_NUM_1
#define PIN_KNOB_B GPIO_NUM_2
#define PIN_CLICK GPIO_NUM_0
#define PIN_BUZZER GPIO_NUM_17

static const char *TAG = "board";
static esp_lcd_panel_handle_t panel;
static esp_lcd_panel_io_handle_t io;
static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t touch;
static pcnt_unit_handle_t knob;
static bool cst816, co5300, mirrorX, mirrorY;
static int countsPerDetent = 2, direction = 1, lastCount;
int board_pclk_mhz;
int64_t qspi_us_issue, qspi_us_wait;

static void touch_init(void)
{
    const i2c_master_bus_config_t bc = {
        .i2c_port = I2C_NUM_0, .sda_io_num = PIN_SDA, .scl_io_num = PIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bc, &bus));
    gpio_set_level(PIN_TP_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_TP_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(300));
    int addr = 0;
    if (i2c_master_probe(bus, 0x15, 50) == ESP_OK) { addr = 0x15; cst816 = co5300 = true; }
    else if (i2c_master_probe(bus, 0x2E, 50) == ESP_OK) addr = 0x2E;
    char v[16] = "";
    if (settings_get("lcd.panel", v, sizeof v)) {
        if (!strcmp(v, "co5300")) co5300 = true;
        else if (!strcmp(v, "sh8601")) co5300 = false;
    }
    mirrorX = settings_get("tp.mx", v, sizeof v) && v[0] == '1';
    mirrorY = settings_get("tp.my", v, sizeof v) && v[0] == '1';
    if (!addr) { ESP_LOGW(TAG, "no touch: default SH8601; lcd.panel can override"); return; }
    const i2c_device_config_t dc = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr, .scl_speed_hz = 400000
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &dc, &touch));
    if (cst816) {
        uint8_t awake[] = { 0xFE, 0xFF };
        ESP_ERROR_CHECK(i2c_master_transmit(touch, awake, sizeof awake, 50));
    }
    ESP_LOGI(TAG, "%s touch at 0x%02x", cst816 ? "CST816" : "CHSC5816", addr);
}

static bool touch_read(int *x, int *y)
{
    if (!touch) return false;
    uint8_t d[8];
    int tx, ty;
    if (cst816) {
        uint8_t reg = 0x02;
        if (i2c_master_transmit_receive(touch, &reg, 1, d, 5, 20) != ESP_OK || !(d[0] & 15)) return false;
        tx = ((d[1] & 15) << 8) | d[2]; ty = ((d[3] & 15) << 8) | d[4];
    } else {
        const uint8_t reg[] = { 0x20, 0x00, 0x00, 0x2C };
        if (i2c_master_transmit_receive(touch, reg, sizeof reg, d, sizeof d, 20) != ESP_OK ||
            (d[0] == 0xFF && d[1] == 0) || !d[1]) return false;
        tx = ((d[5] & 15) << 8) | d[2]; ty = ((d[5] >> 4) << 8) | d[3];
    }
    if (tx >= FIG_W || ty >= FIG_H) return false;
    *x = mirrorX ? FIG_W - 1 - tx : tx; *y = mirrorY ? FIG_H - 1 - ty : ty;
    return true;
}

// Both panels use the same QSPI DCS window/pixel transport. Only the CO5300 needs its vendor-page/SPI setup.
static void panel_init(void)
{
    char v[8] = "";
    board_pclk_mhz = settings_get("pclk", v, sizeof v) ? atoi(v) : 40;
    if (board_pclk_mhz < 10 || board_pclk_mhz > 80) board_pclk_mhz = 40;
    const spi_bus_config_t bc = CO5300_PANEL_BUS_QSPI_CONFIG(PIN_SCLK, PIN_D0, PIN_D1, PIN_D2, PIN_D3, FIG_W * 8 * 2);
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bc, SPI_DMA_CH_AUTO));
    esp_lcd_panel_io_spi_config_t ic = CO5300_PANEL_IO_QSPI_CONFIG(PIN_CS, NULL, NULL);
    ic.pclk_hz = board_pclk_mhz * 1000000;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &ic, &io));
    static const uint8_t zero = 0, spi = 0x80, rgb565 = 0x55, control = 0x20;
    static const co5300_lcd_init_cmd_t cmds[] = {
        { 0x11, NULL, 0, 120 },
        { 0xFE, &zero, 1, 0 }, { 0xC4, &spi, 1, 0 },
        { 0x3A, &rgb565, 1, 0 }, { 0x36, &zero, 1, 0 },
        { 0x53, &control, 1, 0 }, { 0x51, &zero, 1, 0 },
        { 0x20, NULL, 0, 0 }, { 0x29, NULL, 0, 10 }
    };
    static co5300_lcd_init_cmd_t sh[sizeof cmds / sizeof cmds[0]];
    int n = 0;
    for (int i = 0; i < (int)(sizeof cmds / sizeof cmds[0]); i++)
        if (co5300 || (cmds[i].cmd != 0xFE && cmds[i].cmd != 0xC4)) sh[n++] = cmds[i];
    co5300_vendor_config_t vc = { .init_cmds = sh, .init_cmds_size = n, .flags.use_qspi_interface = 1 };
    const esp_lcd_panel_dev_config_t pc = {
        .reset_gpio_num = PIN_RST, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB, .bits_per_pixel = 16, .vendor_config = &vc
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_co5300(io, &pc, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    uint16_t *row = heap_caps_calloc(FIG_W, sizeof *row, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    ESP_ERROR_CHECK(row ? ESP_OK : ESP_ERR_NO_MEM);
    for (int y = 0; y < FIG_H; y++) {
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, y, FIG_W, y + 1, row));
        ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(io, 0x02000000, NULL, 0));
    }
    heap_caps_free(row);
    ESP_LOGI(TAG, "%s AMOLED, %dx%d, QSPI %d MHz (hardware unverified)", co5300 ? "CO5300" : "SH8601", FIG_W, FIG_H, board_pclk_mhz);
}

esp_lcd_panel_handle_t board_lcd(void) { return panel; }
esp_lcd_panel_io_handle_t board_lcd_io(void) { return io; }
void board_lcd_sync(void) { ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(io, 0x02000000, NULL, 0)); }
void board_brightness(int pct)
{
    uint8_t v = (pct < 1 ? 1 : pct > 100 ? 100 : pct) * 255 / 100;
    ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(io, 0x02005100, &v, 1));
}
void board_screen(bool on)
{
    ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(io, on ? 0x02001100 : 0x02001000, NULL, 0));
    vTaskDelay(pdMS_TO_TICKS(120));
}
uint32_t board_te_count(int64_t *t) { if (t) *t = 0; return 0; }
bool board_te_wait(int waiter, uint32_t n, int ms) { return false; }
int board_te_period_us(void) { return 0; }

static void knob_init(void)
{
    char v[8] = "";
    if (settings_get("knob.cpd", v, sizeof v) && atoi(v) >= 1 && atoi(v) <= 8) countsPerDetent = atoi(v);
    if (settings_get("knob.dir", v, sizeof v) && atoi(v) == -1) direction = -1;
    const pcnt_unit_config_t uc = { .high_limit = 30000, .low_limit = -30000, .flags.accum_count = 1 };
    ESP_ERROR_CHECK(pcnt_new_unit(&uc, &knob));
    const pcnt_glitch_filter_config_t fc = { .max_glitch_ns = 1000 };
    ESP_ERROR_CHECK(pcnt_unit_set_glitch_filter(knob, &fc));
    pcnt_channel_handle_t a, b;
    const pcnt_chan_config_t ca = { .edge_gpio_num = PIN_KNOB_A, .level_gpio_num = PIN_KNOB_B };
    const pcnt_chan_config_t cb = { .edge_gpio_num = PIN_KNOB_B, .level_gpio_num = PIN_KNOB_A };
    ESP_ERROR_CHECK(pcnt_new_channel(knob, &ca, &a));
    ESP_ERROR_CHECK(pcnt_new_channel(knob, &cb, &b));
    // Clockwise: AB 00 -> 10 -> 11 -> 01 -> 00.
    ESP_ERROR_CHECK(pcnt_channel_set_edge_action(a, PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_DECREASE));
    ESP_ERROR_CHECK(pcnt_channel_set_level_action(a, PCNT_CHANNEL_LEVEL_ACTION_INVERSE, PCNT_CHANNEL_LEVEL_ACTION_KEEP));
    ESP_ERROR_CHECK(pcnt_channel_set_edge_action(b, PCNT_CHANNEL_EDGE_ACTION_DECREASE, PCNT_CHANNEL_EDGE_ACTION_INCREASE));
    ESP_ERROR_CHECK(pcnt_channel_set_level_action(b, PCNT_CHANNEL_LEVEL_ACTION_INVERSE, PCNT_CHANNEL_LEVEL_ACTION_KEEP));
    ESP_ERROR_CHECK(pcnt_unit_add_watch_point(knob, 30000));
    ESP_ERROR_CHECK(pcnt_unit_add_watch_point(knob, -30000));
    ESP_ERROR_CHECK(pcnt_unit_enable(knob));
    ESP_ERROR_CHECK(pcnt_unit_clear_count(knob));
    ESP_ERROR_CHECK(pcnt_unit_start(knob));
}

static portMUX_TYPE inputLock = portMUX_INITIALIZER_UNLOCKED;
static int injectedKnob;
static volatile bool injectedClick;
static volatile int64_t clickUntil;
static int knob_count(void) { int n = 0; if (knob) pcnt_unit_get_count(knob, &n); return n; }
int board_knob_take(void)
{
    int c = knob_count(), d = (c - lastCount) / countsPerDetent;
    lastCount += d * countsPerDetent;
    portENTER_CRITICAL(&inputLock);
    int injected = injectedKnob; injectedKnob = 0;
    portEXIT_CRITICAL(&inputLock);
    return d * direction + injected;
}
bool board_knob_pressed(void) { return gpio_get_level(PIN_CLICK) == 0 || injectedClick || esp_timer_get_time() < clickUntil; }
bool board_top(void) { return board_knob_pressed(); }
bool board_bottom(void) { return false; }   // GPIO0 is BOOT and the click, not a second button.

static volatile bool fingerDown, fingerPending;
static volatile int64_t fingerStart, fingerDuration;
static volatile int fingerXY[4];
static void inject_touch(int x0, int y0, int x1, int y1, float secs)
{
    fingerDown = false; fingerPending = false;
    fingerXY[0] = x0; fingerXY[1] = y0; fingerXY[2] = x1; fingerXY[3] = y1;
    fingerDuration = (int64_t)(secs * 1000000); fingerStart = 0; fingerPending = true;
}
bool board_touch(int *x, int *y)
{
    if (fingerPending) { fingerStart = esp_timer_get_time(); fingerPending = false; }
    if (fingerDown || fingerStart) {
        int64_t elapsed = esp_timer_get_time() - fingerStart;
        if (fingerDown || elapsed <= fingerDuration) {
            float k = fingerDown || !fingerDuration ? 0 : (float)elapsed / fingerDuration;
            *x = fingerXY[0] + (int)((fingerXY[2] - fingerXY[0]) * k);
            *y = fingerXY[1] + (int)((fingerXY[3] - fingerXY[1]) * k);
            return true;
        }
        fingerStart = 0; return false;
    }
    return touch_read(x, y);
}
static void cmd_knob(const char *a, const char *b)
{
    printf("@OK knob count %d, %d edges a detent, direction %+d, pressed %d\n",
           knob_count(), countsPerDetent, direction, board_knob_pressed());
}
static void cmd_in(const char *a, const char *rest)
{
    const char *r = rest ? rest : "";
    char w[16] = "";
    float f[5] = { 0, 0, 0.1f, 0, 0 };
    if (!a) goto bad;
    if (!strcmp(a, "button")) {
        int used = 0;
        if (sscanf(r, "%15s %n", w, &used) != 1 || strcmp(w, "top")) goto bad;
        r += used;
        a = "knob";
    }
    if (!strcmp(a, "knob")) {
        float secs = 1.0f;
        if (sscanf(r, "%15s %f", w, &secs) < 1 || !isfinite(secs) || secs < 0 || secs > 60) goto bad;
        if (!strcmp(w, "press") || !strcmp(w, "hold"))
            clickUntil = esp_timer_get_time() + (int64_t)((w[0] == 'p' ? 0.08f : secs) * 1000000);
        else if (!strcmp(w, "down") || !strcmp(w, "up")) injectedClick = w[0] == 'd';
        else {
            char *end; long n = strtol(w, &end, 10);
            if (*end || n < -10000 || n > 10000) goto bad;
            portENTER_CRITICAL(&inputLock);
            injectedKnob += (int)n;
            portEXIT_CRITICAL(&inputLock);
        }
    } else if (!strcmp(a, "up")) { fingerDown = fingerPending = false; fingerStart = 0; }
    else if (!strcmp(a, "swipe")) {
        static const struct { const char *name; int x0, y0, x1, y1; } s[] = {
            { "up", 233, 380, 233, 100 }, { "down", 233, 100, 233, 380 },
            { "left", 380, 233, 100, 233 }, { "right", 100, 233, 380, 233 }, { "back", 12, 233, 400, 233 }
        };
        if (sscanf(r, "%15s", w) != 1) goto bad;
        int i; for (i = 0; i < 5 && strcmp(w, s[i].name); i++) {}
        if (i == 5) goto bad;
        inject_touch(s[i].x0 * FIG_W / FIG_REF_W, s[i].y0 * FIG_H / FIG_REF_H,
                     s[i].x1 * FIG_W / FIG_REF_W, s[i].y1 * FIG_H / FIG_REF_H, 0.25f);
    } else {
        int n = sscanf(r, "%f %f %f %f %f", &f[0], &f[1], &f[2], &f[3], &f[4]);
        bool drag = !strcmp(a, "drag"), hold = !strcmp(a, "hold");
        if (strcmp(a, "tap") && !hold && !drag && strcmp(a, "down") && strcmp(a, "move")) goto bad;
        if (n < (drag ? 5 : 2)) goto bad;
        for (int i = 0; i < n; i++) {
            float max = i == (drag ? 4 : 2) ? 60 : FIG_W - 1;
            if (!isfinite(f[i]) || f[i] < 0 || f[i] > max) goto bad;
        }
        if (drag) inject_touch(f[0], f[1], f[2], f[3], f[4]);
        else if (a[0] == 'd' || a[0] == 'm') {
            fingerPending = false; fingerStart = 0;
            fingerXY[0] = f[0]; fingerXY[1] = f[1]; fingerDown = true;
        } else inject_touch(f[0], f[1], f[0], f[1], n >= 3 ? f[2] : hold ? 1 : 0.1f);
    }
    printf("@OK in %s\n", a); return;
bad:
    printf("@ERR in tap|hold|drag|swipe|down|move|up|knob|button top (no separate bottom button)\n");
}

extern void pm__input_isr(void);
static bool wakeReady;
static struct { gpio_num_t pin; int active; } wake[] = {
    { PIN_CLICK, 0 }, { PIN_TP_INT, 0 }, { PIN_KNOB_A, 0 }, { PIN_KNOB_B, 0 }
};
static void IRAM_ATTR wake_isr(void *arg)
{
    gpio_ll_intr_disable(&GPIO, (uint32_t)(uintptr_t)arg);
    pm__input_isr();
}
int board_wake_arm(void)
{
    int active = fingerDown || fingerPending || fingerStart || injectedClick || esp_timer_get_time() < clickUntil;
    if (!wakeReady) return active + 1;
    for (int i = 0; i < (int)(sizeof wake / sizeof wake[0]); i++) {
        int lv = gpio_get_level(wake[i].pin);
        if (wake[i].pin == PIN_KNOB_A || wake[i].pin == PIN_KNOB_B) wake[i].active = !lv;
        else if (lv == wake[i].active) { active++; continue; }
        gpio_wakeup_enable(wake[i].pin, wake[i].active ? GPIO_INTR_HIGH_LEVEL : GPIO_INTR_LOW_LEVEL);
        gpio_intr_enable(wake[i].pin);
    }
    return active;
}
void board_wake_disarm(void)
{
    if (!wakeReady) return;
    for (int i = 0; i < (int)(sizeof wake / sizeof wake[0]); i++) {
        gpio_intr_disable(wake[i].pin); gpio_wakeup_disable(wake[i].pin);
    }
}
static void wake_init(void)
{
    esp_err_t e = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) return;
    for (int i = 0; i < (int)(sizeof wake / sizeof wake[0]); i++)
        ESP_ERROR_CHECK(gpio_isr_handler_add(wake[i].pin, wake_isr, (void *)(uintptr_t)wake[i].pin));
    const gpio_num_t keep[] = { PIN_ENABLE, PIN_SCLK, PIN_D0, PIN_D1, PIN_D2, PIN_D3, PIN_CS, PIN_RST,
                                PIN_SDA, PIN_SCL, PIN_TP_RST, PIN_BUZZER };
    for (int i = 0; i < (int)(sizeof keep / sizeof keep[0]); i++) gpio_sleep_sel_dis(keep[i]);
    wakeReady = true;
}

const char *board_name(void) { return "LILYGO T-Encoder Pro"; }
uint32_t board_caps(void) { return BOARD_CAP_KNOB | BOARD_CAP_EMISSIVE | (touch ? BOARD_CAP_TOUCH : 0); }
void *board_i2c(void) { return bus; }
int board_led_count(void) { return 0; }
void board_leds(const uint8_t *rgb, int n) {}
void board_pmu_guard(void) {}
void board_pmu_longpress(bool on) {}
void board_power_off(void) { ESP_LOGW(TAG, "no software power-off; disconnect USB"); }
bool board_accel(float *ax, float *ay, float *az) { return false; }
bool board_imu_read(float a[3], float g[3]) { return false; }
void board_imu_power(bool on) {}
bool board_imu_present(void) { return false; }
int board_battery(bool *usb, bool *charging) { if (usb) *usb = true; if (charging) *charging = false; return -1; }
int board_battery_mv(void) { return 0; }
esp_codec_dev_handle_t board_speaker(void) { return NULL; }
esp_codec_dev_handle_t board_mic(void) { return NULL; }

void board_init(void)
{
    const gpio_config_t outputs = {
        .pin_bit_mask = BIT64(PIN_ENABLE) | BIT64(PIN_TP_RST) | BIT64(PIN_BUZZER), .mode = GPIO_MODE_OUTPUT
    };
    ESP_ERROR_CHECK(gpio_config(&outputs));
    gpio_set_level(PIN_ENABLE, 1); gpio_set_level(PIN_BUZZER, 0);
    const gpio_config_t inputs = {
        .pin_bit_mask = BIT64(PIN_KNOB_A) | BIT64(PIN_KNOB_B) | BIT64(PIN_CLICK) | BIT64(PIN_TP_INT),
        .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE
    };
    ESP_ERROR_CHECK(gpio_config(&inputs));
    touch_init();
    panel_init();
    knob_init();
    board_brightness(100);
    wake_init();
    fig_console_add("knob", cmd_knob);
    fig_console_add("in", cmd_in);
    extern void perf_register(void);
    perf_register();
}
