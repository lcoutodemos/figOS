// The Waveshare ESP32-S3-Touch-AMOLED-1.75C: round 466 px CO5300 AMOLED, CST9217 touch, ES8311 speaker and ES7210
// two mics, QMI8658 motion sensor, AXP2101 battery chip. The top button (PWR) reaches GPIO3 through an inverter; the
// bottom one is BOOT (GPIO0). Pins and drivers come from Waveshare's BSP; what Meta's Muse Gadget SDK learnt on this
// board (board_waveshare_s3_175c.c, Apache-2.0) is noted where it's used.
#include "fig_os.h"
#include "board.h"
#include "esp_system.h"
#include "gfx.h"

#include "bsp/display.h"
#include "bsp/esp-bsp.h"
#include "bsp/touch.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_lcd_touch.h"
#include "esp_log.h"
#include "board_co5300.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static void pmu_longpress_on(void);
static const char *TAG = "board";

#define PWR_GPIO GPIO_NUM_3
#define BOOT_GPIO GPIO_NUM_0

static esp_lcd_touch_handle_t tp;
static i2c_master_dev_handle_t imu, pmu;
static esp_codec_dev_handle_t spk, mic;

static esp_err_t reg_write(i2c_master_dev_handle_t d, uint8_t reg, uint8_t v)
{
    uint8_t b[2] = { reg, v };
    return i2c_master_transmit(d, b, 2, 50);
}

static esp_err_t reg_read(i2c_master_dev_handle_t d, uint8_t reg, uint8_t *out, size_t n)
{
    return i2c_master_transmit_receive(d, &reg, 1, out, n, 50);
}

static void imu_init(i2c_master_bus_handle_t bus)
{
    // QMI8658 at 0x6B (0x6A on some boards): who-am-I is 0x05
    for (uint8_t addr = 0x6B; addr >= 0x6A; addr--) {
        if (i2c_master_probe(bus, addr, 50) != ESP_OK) continue;
        i2c_device_config_t cfg = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr, .scl_speed_hz = 400000 };
        i2c_master_bus_add_device(bus, &cfg, &imu);
        uint8_t who = 0;
        reg_read(imu, 0x00, &who, 1);
        ESP_LOGI(TAG, "QMI8658 at 0x%02x, who-am-I 0x%02x", addr, who);
        if (who != 0x05) { i2c_master_bus_rm_device(imu); imu = NULL; continue; }
        reg_write(imu, 0x60, 0xB0);                   // soft reset
        vTaskDelay(pdMS_TO_TICKS(20));
        reg_write(imu, 0x02, 0x60);                   // CTRL1: register auto-increment, little-endian
        reg_write(imu, 0x03, 0x15);                   // CTRL2: ±4 g, 250 Hz
        reg_write(imu, 0x04, 0x75);                   // CTRL3: gyro ±2048 °/s, 250 Hz (a quick turn of the wrist passes
                                                      //  500 °/s: at ±512 the excess was clipped and lost)
        reg_write(imu, 0x08, 0x00);                   // CTRL7: both off until an app starts the IMU service (imu.c)
        return;
    }
    ESP_LOGW(TAG, "no QMI8658");
}

// The AXP2101, set up as the Muse SDK does it on this board (muse_pmu.c): what it holds survives a reboot while the
// battery is in, so everything is set explicitly.
static void pmu_init(i2c_master_bus_handle_t bus)
{
    if (i2c_master_probe(bus, 0x34, 50) != ESP_OK) { ESP_LOGW(TAG, "no AXP2101"); return; }
    i2c_device_config_t cfg = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x34, .scl_speed_hz = 400000 };
    i2c_master_bus_add_device(bus, &cfg, &pmu);
    uint8_t v = 0;
    reg_read(pmu, 0x18, &v, 1);
    reg_write(pmu, 0x18, (v & ~0x01) | 0x08);          // its watchdog off (bit 0; an earlier build set it), gauge on (bit 3)
    // The PWR key is the top button. Holding it 10 s always turns the board off (REG 22H bit 1, "PWRON > OFFLEVEL as
    // POWEROFF source"; REG 27H OFFLEVEL bits 3:2), and nothing switches that off: the PMU acts on its own, so it's the
    // way out of any hang, even one before figOS's code runs (2026-10-31; apps keep a top-button hold under 10 s: an app
    // sends at 9 s). Bits 0 and 2 of 22H (restart-instead-of-off, over-temperature off) stay as they are; ONLEVEL
    // (27H bits 1:0) too.
    reg_read(pmu, 0x27, &v, 1);
    reg_write(pmu, 0x27, (v & ~0x0C) | 0x0C);
    board_pmu_longpress(true);
    // and on again before every software restart (the PMU keeps its registers through an ESP reset): a restart that
    // then hangs before this code runs again can still be turned off by holding PWR 10 s (2026-10-25: a restart out of
    // safe mode hung after the bootloader with the long press off, and only pulling the power helped)
    esp_register_shutdown_handler(pmu_longpress_on);
    for (int i = 0; i < 3; i++) {                      // interrupts off and cleared: nothing reads them, and a pending
        reg_write(pmu, 0x40 + i, 0);                   // one holds the IRQ line low
        reg_write(pmu, 0x48 + i, 0xFF);
    }
    reg_read(pmu, 0x30, &v, 1);
    reg_write(pmu, 0x30, v | 0x01);                    // battery voltage measured
    // only DCDC1 (3.3 V) and ALDO1 (the codecs) feed anything; the schematic leaves the rest unconnected
    reg_read(pmu, 0x80, &v, 1);
    reg_write(pmu, 0x80, v & (0xE0 | 0x01));
    reg_read(pmu, 0x90, &v, 1);
    reg_write(pmu, 0x90, v & 0x01);
    reg_read(pmu, 0x91, &v, 1);
    reg_write(pmu, 0x91, v & ~0x01);
}

// The panel, set up here rather than by the BSP so its QSPI clock can be chosen: the setting "pclk" in MHz (40 by
// default, as the BSP has it; 53 and 80 are being tried). The init sequence is Waveshare's (the BSP's lcd_init_cmds):
// 0x35 turns the tearing-effect signal on, 0x2A/0x2B the window with the panel's 6-column offset.
static const co5300_lcd_init_cmd_t init_cmds[] = {
    { 0xFE, (uint8_t[]){ 0x20 }, 1, 0 }, { 0x19, (uint8_t[]){ 0x10 }, 1, 0 }, { 0x1C, (uint8_t[]){ 0xA0 }, 1, 0 },
    { 0xFE, (uint8_t[]){ 0x00 }, 1, 0 }, { 0xC4, (uint8_t[]){ 0x80 }, 1, 0 }, { 0x3A, (uint8_t[]){ 0x55 }, 1, 0 },
    { 0x35, (uint8_t[]){ 0x00 }, 1, 0 }, { 0x53, (uint8_t[]){ 0x20 }, 1, 0 }, { 0x51, (uint8_t[]){ 0xFF }, 1, 0 },
    { 0x63, (uint8_t[]){ 0xFF }, 1, 0 }, { 0x2A, (uint8_t[]){ 0x00, 0x06, 0x01, 0xD7 }, 4, 0 },
    { 0x2B, (uint8_t[]){ 0x00, 0x00, 0x01, 0xD1 }, 4, 600 }, { 0x11, NULL, 0, 600 }, { 0x29, NULL, 0, 0 },
};

static const gpio_num_t keep[] = { BSP_LCD_RST, BSP_LCD_TOUCH_RST, BSP_LCD_CS, BSP_LCD_PCLK, BSP_LCD_DATA0, BSP_LCD_DATA1,
    BSP_LCD_DATA2, BSP_LCD_DATA3, GPIO_NUM_13, BSP_I2C_SCL, BSP_I2C_SDA, BSP_POWER_AMP_IO,
    BSP_I2S_SCLK, BSP_I2S_MCLK, BSP_I2S_LCLK, BSP_I2S_DOUT, BSP_I2S_DSIN };
static const round_board_t display = {
    .clk = BSP_LCD_PCLK, .data = { BSP_LCD_DATA0, BSP_LCD_DATA1, BSP_LCD_DATA2, BSP_LCD_DATA3 },
    .cs = BSP_LCD_CS, .rst = BSP_LCD_RST, .te = GPIO_NUM_13, .mhz = 40,
    .init = init_cmds, .ninit = sizeof init_cmds / sizeof init_cmds[0],
    .wake = { { BOOT_GPIO, 0 }, { PWR_GPIO, 1 }, { BSP_LCD_TOUCH_INT, 0 } },
    .keep = keep, .nkeep = sizeof keep / sizeof keep[0],
};

/// The first thing at every boot (fig_run's first line): the AXP2101's 10 s PWR power-off on, before NVS, the store,
/// the core dump, the display or any app, so a hang anywhere after any reset can be turned off by holding the top
/// button. Its own probe and registers only; pmu_init (board_init) repeats it and keeps the handle.
void board_pmu_guard(void)
{
    if (bsp_i2c_init() != ESP_OK) { ESP_LOGE(TAG, "PMU guard: no I2C"); return; }
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (i2c_master_probe(bus, 0x34, 50) != ESP_OK) { ESP_LOGW(TAG, "PMU guard: no AXP2101"); return; }
    i2c_master_dev_handle_t d;
    i2c_device_config_t cfg = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x34, .scl_speed_hz = 400000 };
    if (i2c_master_bus_add_device(bus, &cfg, &d) != ESP_OK) return;
    uint8_t v = 0, now = 0;
    reg_read(d, 0x27, &v, 1); reg_write(d, 0x27, (v & ~0x0C) | 0x0C);     // OFFLEVEL 10 s
    reg_read(d, 0x22, &v, 1); reg_write(d, 0x22, v | 0x02);                // PWRON > OFFLEVEL powers off
    reg_read(d, 0x22, &now, 1);
    i2c_master_bus_rm_device(d);
    ESP_LOGI(TAG, "PMU guard: the 10 s power-off %s at boot (REG 22H 0x%02x -> 0x%02x)", now & 0x02 ? "on" : "NOT on", v, now);
}

void board_init(void)
{
    ESP_ERROR_CHECK(bsp_i2c_init());
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();

    // The BSP's draw buffers live in PSRAM and each flush from them needs a 46 KB internal bounce buffer, which can't
    // be had once Wi-Fi is up (Muse SDK). So only the panel comes from the BSP; gfx.c sends from its own small
    // internal bands.
    round_display_init(&display);
    board_brightness(100);

    const bsp_display_cfg_t tcfg = { .touch_flags = { .mirror_x = 1, .mirror_y = 1 } };
    if (bsp_touch_new(&tcfg, &tp) != ESP_OK) { ESP_LOGW(TAG, "no touch"); tp = NULL; }
#if TE_RAW_ISR
    gpio_intr_disable(BSP_LCD_TOUCH_INT);                    // its interrupt has no reader (touch is polled)
    gpio_set_intr_type(BSP_LCD_TOUCH_INT, GPIO_INTR_DISABLE);
#endif

    gpio_config_t g = { .pin_bit_mask = BIT64(PWR_GPIO) | BIT64(BOOT_GPIO), .mode = GPIO_MODE_INPUT };
    gpio_config(&g);
    gpio_set_pull_mode(BOOT_GPIO, GPIO_PULLUP_ONLY);

    round_input_init();
    imu_init(bus);
    pmu_init(bus);

    spk = bsp_audio_codec_speaker_init();
    mic = bsp_audio_codec_microphone_init();
    if (!spk || !mic) ESP_LOGE(TAG, "audio codecs missing");
}

static void pmu_longpress_on(void) { board_pmu_longpress(true); }
void board_pmu_longpress(bool on)
{
    uint8_t v = 0, now = 0xFF;
    if (!pmu || reg_read(pmu, 0x22, &v, 1) != ESP_OK) return;
    reg_write(pmu, 0x22, on ? (v | 0x02) : (v & ~0x02));
    reg_read(pmu, 0x22, &now, 1);
    ESP_LOGI(TAG, "AXP2101 PWR long-press (10 s) power-off %s (REG 22H 0x%02x -> 0x%02x)", now & 0x02 ? "on" : "off", v, now);
}

void board_power_off(void)
{
    ESP_LOGW(TAG, "power off (AXP2101)");
    vTaskDelay(pdMS_TO_TICKS(50));                     // the log line out first
    if (pmu) {
        uint8_t v = 0;
        if (reg_read(pmu, 0x10, &v, 1) == ESP_OK) reg_write(pmu, 0x10, v | 0x01);   // REG 10H bit 0: software power-off
        else ESP_LOGE(TAG, "power off: REG 10H unreadable, nothing written");
    }
    vTaskDelay(pdMS_TO_TICKS(500));
    ESP_LOGW(TAG, "still on after the power-off (USB power holds the rails up?)");
}

void *board_i2c(void) { return bsp_i2c_get_handle(); }
const char *board_name(void) { return "Waveshare ESP32-S3 Touch AMOLED 1.75\""; }
uint32_t board_caps(void)
{
    uint32_t c = BOARD_CAP_TOUCH | BOARD_CAP_TOP | BOARD_CAP_BOTTOM | BOARD_CAP_TE | BOARD_CAP_EMISSIVE;
    if (imu) c |= BOARD_CAP_IMU;
    if (spk) c |= BOARD_CAP_SPEAKER;
    if (mic) c |= BOARD_CAP_MIC;
    if (pmu) c |= BOARD_CAP_BATTERY | BOARD_CAP_POWER_OFF;
    return c;
}

bool board_touch_read(int *x, int *y)
{
    if (!tp) return false;
    esp_lcd_touch_read_data(tp);
    esp_lcd_touch_point_data_t p[1];
    uint8_t n = 0;
    if (esp_lcd_touch_get_data(tp, p, &n, 1) != ESP_OK || n == 0) return false;
    *x = p[0].x; *y = p[0].y;
    return true;
}

bool board_top(void)
{
    // held from switching the board on: not a press until it has been let go once (Muse SDK)
    static bool armed;
    bool down = gpio_get_level(PWR_GPIO) == 1;
    if (!down) armed = true;
    return (armed && down) || round_button_injected(0);
}
bool board_bottom(void) { return gpio_get_level(BOOT_GPIO) == 0 || round_button_injected(1); }

bool board_accel(float *ax, float *ay, float *az)
{
    if (!imu) return false;
    uint8_t b[6];
    if (reg_read(imu, 0x35, b, 6) != ESP_OK) return false;
    const float k = 4.0f / 32768.0f;
    *ax = (int16_t)(b[0] | b[1] << 8) * k;
    *ay = (int16_t)(b[2] | b[3] << 8) * k;
    *az = (int16_t)(b[4] | b[5] << 8) * k;
    return true;
}

bool board_imu_read(float a[3], float g[3])
{
    if (!imu) return false;
    uint8_t b[12];
    if (reg_read(imu, 0x35, b, 12) != ESP_OK) return false;
    const float ka = 4.0f / 32768.0f, kg = 2048.0f / 32768.0f;
    for (int i = 0; i < 3; i++) {
        a[i] = (int16_t)(b[2 * i] | b[2 * i + 1] << 8) * ka;
        g[i] = (int16_t)(b[6 + 2 * i] | b[7 + 2 * i] << 8) * kg;
    }
    return true;
}

void board_imu_power(bool on)
{
    if (!imu) return;
    // CTRL5: the chip's own low-pass filters on (mode 3: 13.37 % of the ODR) for both; CTRL7: accel + gyro on, or off
    if (on) reg_write(imu, 0x06, 0x77);
    reg_write(imu, 0x08, on ? 0x03 : 0x00);
}

bool board_imu_present(void) { return imu != NULL; }

int board_battery(bool *usb, bool *charging)
{
    if (charging) *charging = false;
    if (!pmu) { if (usb) *usb = true; return -1; }
    uint8_t st = 0, st2 = 0, pct = 0;
    reg_read(pmu, 0x00, &st, 1);
    reg_read(pmu, 0x01, &st2, 1);
    if (usb) *usb = st & 0x20;                        // VBUS good
    if (charging) *charging = (st & 0x08) && ((st2 >> 5) & 3) == 1;
    if (!(st & 0x08)) return -1;                      // no battery
    reg_read(pmu, 0xA4, &pct, 1);
    return pct <= 100 ? pct : -1;
}

int board_battery_mv(void)
{
    uint8_t b[2];
    if (!pmu || reg_read(pmu, 0x34, b, 2) != ESP_OK) return 0;   // REG 34H/35H: VBAT, 14 bits, 1 mV a step
    return ((b[0] & 0x3F) << 8) | b[1];
}

esp_codec_dev_handle_t board_speaker(void) { return spk; }
esp_codec_dev_handle_t board_mic(void) { return mic; }
