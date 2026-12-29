// M5Stack StopWatch (C152). See docs/stopwatch.md for the schematics, chip manuals and reference firmware.
// M5PM1 handles the separate power key. The two app buttons and touch interrupt go straight to the S3.
#include "board.h"
#include "board_co5300.h"
#include "stopwatch_data.h"
#include "third_party/bmi270/config.h"
#include "console.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "stopwatch";
enum { KEY_A = 2, KEY_B = 1, TP_INT = 13, LCD_CS = 39, SDA = 47, SCL = 48 };
enum { AUDIO_EN = 1 << 2, TP_RST = 1 << 3, LCD_RST = 1 << 4, L3B_EN = 1 << 7 }; // GPIO_OUT_L
enum { MOTOR = 1 << 0, PA_EN = 1 << 1 };                                         // GPIO_OUT_H
static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t pmu, ioe, touch, imu, rtc;
static esp_codec_dev_handle_t codec;
static TaskHandle_t vibrator;

void *board_i2c(void) { return bus; }

static i2c_master_dev_handle_t device(uint8_t addr)
{
    if (i2c_master_probe(bus, addr, 30) != ESP_OK) return NULL;
    // The PMU and expander start in standard mode (SPD = 0). Only fast peripherals use 400 kHz.
    i2c_device_config_t cfg = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr,
                                .scl_speed_hz = (addr == 0x68 || addr == 0x15) ? 400000 : 100000 };
    i2c_master_dev_handle_t d;
    return i2c_master_bus_add_device(bus, &cfg, &d) == ESP_OK ? d : NULL;
}

static bool rd(i2c_master_dev_handle_t d, uint8_t reg, uint8_t *b, size_t n)
{
    return d && i2c_master_transmit_receive(d, &reg, 1, b, n, 40) == ESP_OK;
}

static bool write_bytes(i2c_master_dev_handle_t d, uint8_t reg, const uint8_t *b, size_t n)
{
    uint8_t buf[33] = { reg };
    if (!d || n > sizeof buf - 1) return false;
    memcpy(buf + 1, b, n);
    return i2c_master_transmit(d, buf, n + 1, 40) == ESP_OK;
}

static bool wr(i2c_master_dev_handle_t d, uint8_t reg, uint8_t v) { return write_bytes(d, reg, &v, 1); }
static bool wr16(i2c_master_dev_handle_t d, uint8_t reg, uint16_t v)
{
    return write_bytes(d, reg, (uint8_t[]){ v, v >> 8 }, 2);
}

static bool change(i2c_master_dev_handle_t d, uint8_t reg, unsigned mask, unsigned value)
{
    uint8_t v;
    return rd(d, reg, &v, 1) && wr(d, reg, (v & ~mask) | (value & mask));
}

// Also called before the boot menu can poll B. Leave the charge current and external port alone.
void board_pmu_guard(void)
{
    if (bus) return;
    gpio_config_t keys = { .pin_bit_mask = BIT64(KEY_A) | BIT64(KEY_B) | BIT64(TP_INT),
                           .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE };
    ESP_ERROR_CHECK(gpio_config(&keys));
    i2c_master_bus_config_t cfg = { .i2c_port = I2C_NUM_0, .sda_io_num = SDA, .scl_io_num = SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true };
    ESP_ERROR_CHECK(i2c_new_master_bus(&cfg, &bus));
    uint8_t id[2] = {0};
    for (int i = 0; i < 4; i++) {
        if (!pmu) pmu = device(0x6e);
        if (rd(pmu, 0, id, 2) && sw_u16(id) == 0x2050) {
            if (wr(pmu, 0x09, 0) && wr(pmu, 0x0a, 0) &&               // I2C awake, watchdog off
                change(pmu, 0x06, 0x06, 0x06) && change(pmu, 0x07, 0x20, 0x20) && // RTC LDO hold
                change(pmu, 0x16, 0x30, 0) && change(pmu, 0x10, 4, 0) && change(pmu, 0x14, 0x30, 0)) {
                // USB resets can leave the factory demo's single-click override in the PMU.
                // Keep the separate hardware key available even when the OS isn't responding.
                if (!change(pmu, 0x49, 1, 0) || !change(pmu, 0x4a, 1, 0))
                    ESP_LOGW(TAG, "could not restore the hardware power key");
                return;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (pmu) i2c_master_bus_rm_device(pmu);
    pmu = NULL;
    ESP_LOGW(TAG, "M5PM1 unavailable (type 0x%04x)", sw_u16(id));
}

void board_pmu_longpress(bool on) { (void)on; }
void board_power_off(void)
{
    // The IMU shares the RTC's retained LDO. Shut its sensors down even when leaving a motion app.
    board_imu_power(false);
    board_vibrate(0);
    if (!wr(pmu, 0x0c, 0xa1)) ESP_LOGE(TAG, "power-off failed");
}

int board_battery_mv(void)
{
    uint8_t b[2];
    return rd(pmu, 0x22, b, 2) ? sw_u16(b) : 0;
}

int board_battery(bool *usb, bool *charging)
{
    static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    static sw_gauge_t gauge;
    uint8_t src, pins;
    bool ok = rd(pmu, 4, &src, 1);
    if (usb) *usb = !ok || (src & 1);                    // keep USB awake if power status is unavailable
    if (charging) *charging = ok && (src & 3) && rd(pmu, 0x12, &pins, 1) && !(pins & 4);
    if (!ok || !(src & 4)) return -1;
    // The frame loop and console share the estimate. Never hold a spinlock over I2C.
    uint32_t now = esp_timer_get_time() / 1000;
    portENTER_CRITICAL(&mux);
    sw_gauge_t g = gauge;
    portEXIT_CRITICAL(&mux);
    if (sw_due(g, src, now)) {
        g = sw_filter(g, src, now, board_battery_mv());
        portENTER_CRITICAL(&mux);
        gauge = g;
        portEXIT_CRITICAL(&mux);
    }
    return sw_percent(g.mv);
}

static bool expander_init(void)
{
    for (int i = 0; i < 10 && !ioe; i++) {
        ioe = device(0x4f);
        if (!ioe) ioe = device(0x6f);                     // second address in M5Stack's factory firmware
        if (!ioe) vTaskDelay(pdMS_TO_TICKS(20));
    }
    unsigned low = L3B_EN | LCD_RST | TP_RST | AUDIO_EN;
    unsigned high = MOTOR | PA_EN;
    // Preload safe levels before switching to push-pull outputs. Leave the rear port mux and unused pins alone.
    if (!wr(ioe, 0x23, 0) || !wr16(ioe, 0x1b, 0) || !wr16(ioe, 0x1d, 0) ||
        !change(ioe, 5, low, L3B_EN) || !change(ioe, 6, high, 0) ||
        !change(ioe, 0x13, low, 0) || !change(ioe, 0x14, high, 0) ||
        !change(ioe, 3, low, low) || !change(ioe, 4, high, high)) return false;
    for (int i = 0; i < 4; i++) {
        uint8_t pins;
        vTaskDelay(pdMS_TO_TICKS(80));
        if (rd(ioe, 7, &pins, 1) && (pins & L3B_EN)) {
            if (!change(ioe, 5, LCD_RST | TP_RST, LCD_RST | TP_RST)) return false;
            vTaskDelay(pdMS_TO_TICKS(50));
            return true;
        }
        change(ioe, 5, L3B_EN, L3B_EN);
    }
    return false;
}

static const co5300_lcd_init_cmd_t init_cmds[] = {
    { 0x11, NULL, 0, 150 }, { 0xc4, (uint8_t[]){ 0x80 }, 1, 0 },
    { 0x35, (uint8_t[]){ 0x80 }, 1, 0 }, { 0x44, (uint8_t[]){ 1, 0xd2 }, 2, 0 },  // TE at scanline 466
    { 0x53, (uint8_t[]){ 0x20 }, 1, 0 }, { 0x20, NULL, 0, 0 },
    { 0x36, (uint8_t[]){ 0 }, 1, 0 }, { 0x51, (uint8_t[]){ 0xa0 }, 1, 0 }, { 0x29, NULL, 0, 0 },
};
static const gpio_num_t keep[] = { LCD_CS, 40, 41, 42, 46, 45, 38, SDA, SCL, 18, 17, 15, 16, 21 };
static const round_board_t display = {
    .clk = 40, .data = { 41, 42, 46, 45 }, .cs = LCD_CS, .rst = GPIO_NUM_NC, .te = 38, .mhz = 80,
    .init = init_cmds, .ninit = sizeof init_cmds / sizeof init_cmds[0],
    .wake = { { KEY_B, 0 }, { KEY_A, 0 }, { TP_INT, 0 } }, .keep = keep, .nkeep = sizeof keep / sizeof keep[0],
};

bool board_top(void) { return !gpio_get_level(KEY_A) || round_button_injected(0); }
bool board_bottom(void) { return !gpio_get_level(KEY_B) || round_button_injected(1); }
static bool cst9217;
static bool touch_reg(uint16_t reg, uint8_t *b, size_t n)
{
    uint8_t cmd[] = { reg >> 8, reg };
    return i2c_master_transmit_receive(touch, cmd, 2, b, n, 20) == ESP_OK;
}

static bool touch_init(void)
{
    touch = device(0x15);
    uint8_t id[4];
    if (rd(touch, 0xa7, id, 1) && id[0] && id[0] != 0xff) {
        ESP_LOGI(TAG, "CST820B id 0x%02x", id[0]);
        wr(touch, 0xfa, 0x20);                 // interrupt on change
        wr(touch, 0xed, 20);                   // 2 ms low pulse (M5GFX)
        return true;
    }
    // As in the factory demo, identify the alternate controller before using its report format.
    if (touch) i2c_master_bus_rm_device(touch);
    touch = NULL;
    for (int i = 0; i < 3; i++) {
        if (!touch) touch = device(0x5a);
        if (wr(touch, 0xd1, 1)) {
            vTaskDelay(pdMS_TO_TICKS(10));
            if (touch_reg(0xd1fc, id, 4) && id[2] == 0xca && id[3] == 0xca &&
                touch_reg(0xd204, id, 4) && id[2] == 0x17 && id[3] == 0x92 && wr(touch, 0xd1, 9)) {
                vTaskDelay(pdMS_TO_TICKS(5));
                cst9217 = true;
                ESP_LOGI(TAG, "CST9217");
                return true;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }
    if (touch) i2c_master_bus_rm_device(touch);
    return false;
}

bool board_touch_read(int *x, int *y)
{
    uint8_t b[15];
    if (!cst9217) return rd(touch, 2, b, 5) && sw_touch(b, x, y);
    static sw_finger_t finger = { .id = -1 };
    // Acknowledge only a fresh report. Between reports the same finger is still down.
    if (!touch_reg(0xd000, b, sizeof b)) { finger.id = -1; return false; }
    sw_finger_t next = finger;
    if (sw_report(&next, b) && write_bytes(touch, 0xd0, (uint8_t[]){ 0, 0xab }, 2)) finger = next;
    if (finger.id < 0) return false;
    *x = finger.x; *y = finger.y;
    return true;
}

// RX8130CE. VLF means the calendar may have been lost. The flag is cleared only after a successful set.
bool board_rtc_read(time_t *t)
{
    uint8_t status[2], calendar[7];
    return rd(rtc, 0x1d, status, 2) && !(status[0] & 2) && !(status[1] & 0x40) &&
           rd(rtc, 0x10, calendar, 7) && sw_calendar(calendar, t);
}

bool board_rtc_write(time_t t)
{
    uint8_t ctrl, b[7];
    if (!sw_calendar_encode(t, b) || !rd(rtc, 0x1e, &ctrl, 1) || !wr(rtc, 0x1e, ctrl | 0x40)) return false;
    bool ok = write_bytes(rtc, 0x10, b, 7);
    // Always restart the oscillator divider, even if the transfer failed.
    return wr(rtc, 0x1e, ctrl & ~0x40) && ok && change(rtc, 0x1d, 2, 0);
}

// BMI270. The Bosch maximum-FIFO image enables the base sensors without the optional feature engine.
static bool imu_init(void)
{
    imu = device(0x68);
    uint8_t v;
    if (!rd(imu, 0, &v, 1) || v != 0x24 || !wr(imu, 0x7e, 0xb6)) return false;
    vTaskDelay(pdMS_TO_TICKS(5));
    if (!wr(imu, 0x7c, 0)) return false;              // disable advanced power save for configuration
    vTaskDelay(pdMS_TO_TICKS(2));
    if (!wr(imu, 0x59, 0)) return false;
    const uint8_t *image = bmi270_maximum_fifo_config_file;
    for (size_t i = 0; i < sizeof bmi270_maximum_fifo_config_file; i += 32) {
        size_t left = sizeof bmi270_maximum_fifo_config_file - i;
        uint8_t addr[] = { (i >> 1) & 15, i >> 5 };  // 12-bit word address, low nibble first
        if (!write_bytes(imu, 0x5b, addr, 2) || !write_bytes(imu, 0x5e, image + i, left < 32 ? left : 32)) return false;
    }
    if (!wr(imu, 0x59, 1)) return false;
    for (int i = 0; i < 10; i++) {
        vTaskDelay(pdMS_TO_TICKS(5));
        if (rd(imu, 0x21, &v, 1) && (v & 15) == 1) { // INTERNAL_STATUS: init_ok
            // 100 Hz, normal filtering, ±4 g and ±2000 °/s. Off until requested by imu.c.
            return wr(imu, 0x40, 0xa8) && wr(imu, 0x41, 1) && wr(imu, 0x42, 0xe8) &&
                   wr(imu, 0x43, 0) && wr(imu, 0x7d, 0) && wr(imu, 0x7c, 1);
        }
    }
    return false;
}

static int64_t readyAt;
bool board_imu_present(void) { return imu != NULL; }
void board_imu_power(bool on)
{
    if (!imu) return;
    if (on) {
        if (!wr(imu, 0x7c, 0)) return;
        vTaskDelay(pdMS_TO_TICKS(2));
        if (wr(imu, 0x7d, 6)) readyAt = esp_timer_get_time() + 85000;  // gyro start-up
    } else {
        readyAt = 0;
        wr(imu, 0x7d, 0);
        wr(imu, 0x7c, 1);
    }
}

bool board_imu_read(float a[3], float g[3])
{
    uint8_t b[12];
    if (!readyAt || esp_timer_get_time() < readyAt || !rd(imu, 0x0c, b, sizeof b)) return false;
    sw_motion(b, a, g);
    return true;
}

bool board_accel(float *ax, float *ay, float *az)
{
    float a[3], g[3];
    if (!board_imu_read(a, g)) return false;
    *ax = a[0]; *ay = a[1]; *az = a[2];
    return true;
}

// The I2C bus can block. A short worker owns PWM1, never the frame loop or the system timer callback.
static void vibrate_task(void *arg)
{
    uint32_t ms;
    for (;;) {
        xTaskNotifyWait(0, UINT32_MAX, &ms, portMAX_DELAY);
        if (ms && wr16(ioe, 0x1b, 0x8000 | 3000)) {
            while (ms && xTaskNotifyWait(0, UINT32_MAX, &ms, pdMS_TO_TICKS(ms)) == pdTRUE) {}
        }
        // A failed I2C stop must not leave the motor latched on.
        while (!wr16(ioe, 0x1b, 0)) vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void board_vibrate(unsigned ms)
{
    if (vibrator) xTaskNotify(vibrator, ms > 500 ? 500 : ms, eSetValueWithOverwrite);
}

static void cmd_vibrate(const char *arg, const char *rest)
{
    if (!vibrator) { printf("@ERR motor unavailable\n"); return; }
    int ms = 100;
    char extra;
    if (arg && (sscanf(arg, "%d%c", &ms, &extra) != 1 || ms < 0 || ms > 500)) {
        printf("@ERR vibrate [0..500 ms]\n"); return;
    }
    board_vibrate(ms);
    printf("@OK vibrate %d ms queued\n", ms);
}

// One ES8311 owns both directions. The speaker amplifier stays off for mic-only use. Between sounds the
// codec and its rail can both sleep. Reapply the codec registers on the next open after removing power.
static const audio_codec_if_t *es8311;
static es8311_codec_cfg_t codecConfig;
static i2s_chan_handle_t tx, rx;
static bool audioOn, ampOn;

// ES8311 is a clock slave. Start both directions before touching its registers, including on reopen.
// esp_codec_dev_open stops the channels to apply the format and esp_codec_dev_close stops them at idle.
static bool start_i2s(void)
{
    if (i2s_channel_enable(tx) != ESP_OK) return false;
    if (i2s_channel_enable(rx) == ESP_OK) return true;
    i2s_channel_disable(tx);
    return false;
}

static void stop_i2s(void)
{
    i2s_channel_disable(rx);
    i2s_channel_disable(tx);
}

static bool audio_rail(bool on)
{
    if (!change(ioe, 5, AUDIO_EN, on ? AUDIO_EN : 0)) return false;
    if (on) vTaskDelay(pdMS_TO_TICKS(10));
    return true;
}

void board_amplifier(bool on)
{
    if (ampOn == on) return;
    if (change(ioe, 6, PA_EN, on ? PA_EN : 0)) ampOn = on;
    if (on) vTaskDelay(pdMS_TO_TICKS(10));
}

bool board_audio_power(bool on)
{
    if (audioOn == on) return true;
    if (on) {
        if (!audio_rail(true) || !start_i2s()) { audio_rail(false); return false; }
        if (es8311->open(es8311, &codecConfig, sizeof codecConfig) != ESP_CODEC_DEV_OK) {
            stop_i2s();
            audio_rail(false);
            return false;
        }
    } else {
        board_amplifier(false);
        es8311->close(es8311);
        audio_rail(false);
    }
    audioOn = on;
    return true;
}

static bool codec_init(void)
{
    if (!audio_rail(true)) return false;
    i2c_master_dev_handle_t probe = device(ES8311_CODEC_DEFAULT_ADDR >> 1);
    if (!probe) return false;
    // ES8311 can NACK its first write after cold power-up. Prime its I2C noise filter as in
    // esp_codec_dev's es8311_open, retrying before the driver begins its register sequence.
    bool ready = wr(probe, 0x44, 0x08) || wr(probe, 0x44, 0x08);
    i2c_master_bus_rm_device(probe);
    if (!ready) return false;
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan.auto_clear = true;
    chan.dma_desc_num = 4;
    chan.dma_frame_num = 128;
    if (i2s_new_channel(&chan, &tx, &rx) != ESP_OK) return false;
    const i2s_std_config_t std = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = { .mclk = 18, .bclk = 17, .ws = 15, .dout = 21, .din = 16 },
    };
    if (i2s_channel_init_std_mode(tx, &std) != ESP_OK || i2s_channel_init_std_mode(rx, &std) != ESP_OK) return false;
    audio_codec_i2s_cfg_t i2s = { .port = I2S_NUM_0, .tx_handle = tx, .rx_handle = rx };
    audio_codec_i2c_cfg_t i2c = { .port = I2C_NUM_0, .addr = ES8311_CODEC_DEFAULT_ADDR, .bus_handle = bus };
    const audio_codec_data_if_t *data = audio_codec_new_i2s_data(&i2s);
    codecConfig = (es8311_codec_cfg_t){
        .ctrl_if = audio_codec_new_i2c_ctrl(&i2c), .gpio_if = audio_codec_new_gpio(),
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH, .pa_pin = GPIO_NUM_NC, .use_mclk = true,
        .mclk_div = 256, .no_dac_ref = true,
    };
    if (!data || !codecConfig.ctrl_if || !codecConfig.gpio_if || !start_i2s()) return false;
    es8311 = es8311_codec_new(&codecConfig);
    if (!es8311) { stop_i2s(); return false; }
    esp_codec_dev_cfg_t cfg = { .dev_type = ESP_CODEC_DEV_TYPE_IN_OUT, .codec_if = es8311, .data_if = data };
    codec = esp_codec_dev_new(&cfg);
    if (!codec) { es8311->close(es8311); stop_i2s(); }
    audioOn = codec != NULL;
    return audioOn;
}

esp_codec_dev_handle_t board_speaker(void) { return codec; }
esp_codec_dev_handle_t board_mic(void) { return codec; }

const char *board_name(void) { return "M5Stack StopWatch"; }
uint32_t board_caps(void)
{
    uint32_t c = BOARD_CAP_TOP | BOARD_CAP_BOTTOM | BOARD_CAP_TE | BOARD_CAP_EMISSIVE;
    if (touch) c |= BOARD_CAP_TOUCH;
    if (imu) c |= BOARD_CAP_IMU;
    if (rtc) c |= BOARD_CAP_RTC;
    if (vibrator) c |= BOARD_CAP_VIBRATION;
    if (codec) c |= BOARD_CAP_SPEAKER | BOARD_CAP_MIC;
    if (pmu) c |= BOARD_CAP_BATTERY | BOARD_CAP_POWER_OFF;
    return c;
}

// Electrical checks over USB. Report the physical keys (never console injections), measured TE period,
// rail/amp outputs and motor PWM read-back, even when the frame loop is waiting with the panel off.
static void cmd_board(const char *arg, const char *rest)
{
    uint8_t src, out[2], pwm[2], vin[2];
    bool outputs = rd(ioe, 5, out, 2);
    printf("@OK board m5stack-stopwatch caps 0x%04lx touch %s A %d B %d INT %d TE %lu period %d us "
           "source %d VIN %d mV audio %d amp %d motor %d\n",
           (unsigned long)board_caps(), !touch ? "absent" : cst9217 ? "CST9217" : "CST820B",
           !gpio_get_level(KEY_A), !gpio_get_level(KEY_B), gpio_get_level(TP_INT),
           (unsigned long)board_te_count(NULL), board_te_period_us(),
           rd(pmu, 4, &src, 1) ? src : -1, rd(pmu, 0x24, vin, 2) ? sw_u16(vin) : -1,
           outputs ? !!(out[0] & AUDIO_EN) : -1, outputs ? !!(out[1] & PA_EN) : -1,
           rd(ioe, 0x1b, pwm, 2) ? sw_u16(pwm) : -1);
}

void board_init(void)
{
    board_pmu_guard();
    gpio_set_level(LCD_CS, 1);
    gpio_set_direction(LCD_CS, GPIO_MODE_OUTPUT);
    if (!expander_init()) {
        ESP_LOGE(TAG, "M5IOE1 or panel rail unavailable");
        if (ioe) i2c_master_bus_rm_device(ioe);
        ioe = NULL;
    }
    round_display_init(&display);
    if (!touch_init()) { touch = NULL; ESP_LOGW(TAG, "no supported touch controller"); }
    round_input_init();
    if (!imu_init()) {
        if (imu) i2c_master_bus_rm_device(imu);
        imu = NULL;
        ESP_LOGW(TAG, "BMI270 initialization failed");
    }
    rtc = device(0x32);
    if (wr16(ioe, 0x25, 5000)) xTaskCreateWithCaps(vibrate_task, "motor", 3072, NULL, 5, &vibrator, MALLOC_CAP_SPIRAM);
    fig_console_add("board", cmd_board);
    fig_console_add("vibrate", cmd_vibrate);
    if (!codec_init()) { audio_rail(false); ESP_LOGW(TAG, "ES8311 unavailable"); }
    ESP_LOGI(TAG, "%s caps 0x%04lx", board_name(), (unsigned long)board_caps());
}
