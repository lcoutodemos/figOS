// The board's hardware, measured from the console (design/os/foundation.md, roadmap 1a):
//   flash                 the flash chip's JEDEC id and physical size, the partition table as the chip has it
//   i2c                   every address that answers on the shared I2C bus
//   rtc                   RX8130CE on the StopWatch, otherwise probe the PCF85063. `rtc int` looks for the GPIO its INT
//                         line reaches (a 2 s countdown timer with its interrupt on, every free GPIO read before and
//                         after)
//   flashbench            the time each flash operation holds the caches off (sector and block erase, page and sector
//                         writes) on a partition no one uses (assets_1, or the old table's "assets")
#include "fig_os.h"
#include "console.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef HOST
#include "board.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "board.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "soc/gpio_reg.h"
#include "soc/io_mux_reg.h"
#include "soc/soc.h"

#ifdef FIG_BOARD_ID
// ESP-IDF places this right after esp_app_desc_t, at app offset 0x120 (24 + 8 + 256).
const char figos_board_tag[32] __attribute__((section(".rodata_custom_desc"))) = "figOS:" FIG_BOARD_ID;
#endif

static void cmd_flash(const char *a, const char *b)
{
    uint32_t id = 0, phys = 0;
    esp_flash_read_id(NULL, &id);
    esp_flash_get_physical_size(NULL, &phys);
    printf("@FLASH id %06lx (manufacturer %02lx, type %02lx, capacity 2^%lu), physical %lu KB, configured %lu KB\n",
           (unsigned long)id, (unsigned long)(id >> 16), (unsigned long)((id >> 8) & 0xff), (unsigned long)(id & 0xff),
           (unsigned long)(phys / 1024), (unsigned long)(esp_flash_default_chip->size / 1024));
    esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, NULL);
    for (; it; it = esp_partition_next(it)) {
        const esp_partition_t *p = esp_partition_get(it);
        printf("@PART %-10s type %d sub 0x%02x at 0x%07lx size 0x%07lx%s\n", p->label, p->type, p->subtype,
               (unsigned long)p->address, (unsigned long)p->size, p->encrypted ? " encrypted" : "");
    }
    esp_partition_iterator_release(it);
}

static void cmd_i2c(const char *a, const char *b)
{
    i2c_master_bus_handle_t bus = (i2c_master_bus_handle_t)board_i2c();
    printf("@I2C");
    for (int addr = 0x08; addr < 0x78; addr++)
        if (i2c_master_probe(bus, addr, 20) == ESP_OK) printf(" 0x%02x", addr);
    printf("\n");
}

#ifdef FIG_BOARD_STOPWATCH
static void cmd_rtc(const char *a, const char *b)
{
    time_t t;
    if (!(board_caps() & BOARD_CAP_RTC)) printf("@RTC absent (0x32)\n");
    else if (!board_rtc_read(&t)) printf("@RTC RX8130CE invalid or stopped\n");
    else printf("@RTC RX8130CE %lld UTC, system delta %lld s\n", (long long)t, (long long)(time(NULL) - t));
}
#else
// ----- the PCF85063 (0x51) -----

static i2c_master_dev_handle_t rtc;
static bool rtc_open(void)
{
    if (rtc) return true;
    i2c_master_bus_handle_t bus = (i2c_master_bus_handle_t)board_i2c();
    if (i2c_master_probe(bus, 0x51, 20) != ESP_OK) return false;
    i2c_device_config_t cfg = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x51, .scl_speed_hz = 400000 };
    return i2c_master_bus_add_device(bus, &cfg, &rtc) == ESP_OK;
}
static bool rr(uint8_t reg, uint8_t *v, size_t n) { return i2c_master_transmit_receive(rtc, &reg, 1, v, n, 50) == ESP_OK; }
static bool rw(uint8_t reg, uint8_t v) { uint8_t m[2] = { reg, v }; return i2c_master_transmit(rtc, m, 2, 50) == ESP_OK; }
static int bcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }

// the GPIOs that could carry an INT line: not the flash/PSRAM bus (26-37), not USB (19, 20); input enabled in the IO
// MUX (FUN_IE: a read-only change, the pin's function and output are left as they are)
static const int cand[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 21, 38, 39, 40, 41, 42,
                            43, 44, 45, 46, 47, 48 };
static uint64_t levels(void)
{
    uint64_t in = REG_READ(GPIO_IN_REG) | (uint64_t)REG_READ(GPIO_IN1_REG) << 32;
    uint64_t m = 0;
    for (size_t i = 0; i < sizeof cand / sizeof cand[0]; i++) m |= 1ULL << cand[i];
    return in & m;
}

static void cmd_rtc(const char *a, const char *b)
{
    if (!rtc_open()) { printf("@RTC absent (nothing answers at 0x51)\n"); return; }
    uint8_t r[0x12];
    if (!rr(0x00, r, sizeof r)) { printf("@RTC read failed\n"); return; }
    printf("@RTC present: ctrl1 %02x ctrl2 %02x offset %02x ram %02x; %s; 20%02d-%02d-%02d %02d:%02d:%02d; timer %02x mode %02x\n",
           r[0], r[1], r[2], r[3], r[4] & 0x80 ? "oscillator stopped since last set (OS flag: time invalid)" : "oscillator running",
           bcd(r[10]), bcd(r[9] & 0x1f), bcd(r[7] & 0x3f), bcd(r[6] & 0x3f), bcd(r[5] & 0x7f), bcd(r[4] & 0x7f), r[0x10], r[0x11]);
    if (!a || strcmp(a, "int")) return;
    for (size_t i = 0; i < sizeof cand / sizeof cand[0]; i++) gpio_input_enable((gpio_num_t)cand[i]);
    // the timer: 2 ticks of 1 Hz, its interrupt on, INT follows TF (a level, not a pulse)
    rw(0x11, 0x00);                        // timer off
    rw(0x01, r[1] & ~0x08);                // TF cleared
    uint64_t before = levels();
    rw(0x10, 2);
    rw(0x11, (2 << 3) | 0x04 | 0x02);      // TCF 1 Hz, TE, TIE, TI_TP = 0 (level)
    vTaskDelay(pdMS_TO_TICKS(3000));
    uint8_t c2 = 0; rr(0x01, &c2, 1);
    uint64_t during = levels();
    rw(0x11, 0x00);
    rw(0x01, c2 & ~0x08);                  // TF cleared: INT released
    vTaskDelay(pdMS_TO_TICKS(50));
    uint64_t after = levels();
    printf("@RTC timer flag %s; GPIOs that changed with INT:", c2 & 0x08 ? "set" : "NOT set");
    int n = 0;
    for (int g = 0; g < 49; g++) {
        uint64_t bit = 1ULL << g;
        if ((before & bit) != (during & bit) && (during & bit) != (after & bit)) { printf(" GPIO%d (%d→%d→%d)", g, !!(before & bit), !!(during & bit), !!(after & bit)); n++; }
    }
    printf(n ? "\n" : " none (INT reaches no free GPIO)\n");
}

#endif

// ----- flash stalls -----

static void cmd_flashbench(const char *a, const char *b)
{
    // asset bank B, unused until updates fill it (1h): then this must move to a scratch region or check updmeta first
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "assets_1");
    if (!p || p->size < 0x40000) { printf("@ERR flashbench: no assets_1 partition (layout 2)\n"); return; }
    uint8_t *page = heap_caps_malloc(4096, MALLOC_CAP_INTERNAL);   // (internal: a PSRAM source would bounce)
    if (!page) { printf("@ERR flashbench: no 4 KB of internal RAM\n"); return; }
    memset(page, 0x5A, 4096);
    struct { const char *what; int n; int64_t min, max, sum; } m[4] = {
        { "erase 4 KB sector", 0, INT64_MAX, 0, 0 }, { "erase 64 KB block", 0, INT64_MAX, 0, 0 },
        { "write 256 B page", 0, INT64_MAX, 0, 0 }, { "write 4 KB", 0, INT64_MAX, 0, 0 } };
#define T(k, call) do { int64_t t0 = esp_timer_get_time(); call; int64_t d = esp_timer_get_time() - t0; \
        m[k].n++; m[k].sum += d; if (d < m[k].min) m[k].min = d; if (d > m[k].max) m[k].max = d; } while (0)
    for (int i = 0; i < 8; i++) T(0, esp_partition_erase_range(p, 0x10000 + i * 4096, 4096));
    for (int i = 0; i < 16; i++) T(2, esp_partition_write(p, 0x10000 + i * 256, page, 256));
    for (int i = 0; i < 4; i++) T(3, esp_partition_write(p, 0x14000 + i * 4096, page, 4096));
    for (int i = 0; i < 4; i++) T(1, esp_partition_erase_range(p, 0x20000 + i * 0x10000, 0x10000));
    esp_partition_erase_range(p, 0x10000, 0x10000);
    // reads (the store's open: 16 B headers, 4 KB sectors into PSRAM through a 4 KB internal buffer, the old 256 B pieces)
    uint8_t *ps = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
    struct { const char *what; int n; int64_t min, max, sum; } r[4] = {
        { "read 16 B", 0, INT64_MAX, 0, 0 }, { "read 4 KB internal", 0, INT64_MAX, 0, 0 },
        { "read 4 KB to PSRAM", 0, INT64_MAX, 0, 0 }, { "read 4 KB 256 B a time", 0, INT64_MAX, 0, 0 } };
#define TR(k, call) do { int64_t t0 = esp_timer_get_time(); call; int64_t d = esp_timer_get_time() - t0; \
        r[k].n++; r[k].sum += d; if (d < r[k].min) r[k].min = d; if (d > r[k].max) r[k].max = d; } while (0)
    for (int i = 0; i < 32; i++) TR(0, esp_partition_read(p, 0x30000 + i * 4096, page, 16));
    for (int i = 0; i < 16; i++) TR(1, esp_partition_read(p, 0x30000 + i * 4096, page, 4096));
    for (int i = 0; ps && i < 16; i++) TR(2, (esp_partition_read(p, 0x30000 + i * 4096, page, 4096), memcpy(ps, page, 4096)));
    for (int i = 0; i < 8; i++) TR(3, for (int k = 0; k < 16; k++) esp_partition_read(p, 0x30000 + i * 4096 + k * 256, page + k * 256, 256));
    heap_caps_free(ps);
    heap_caps_free(page);
    for (int k = 0; k < 4; k++)
        printf("@FLASHBENCH %-22s n %d  min %lld us  avg %lld us  max %lld us\n", r[k].what, r[k].n, r[k].min,
               r[k].sum / (r[k].n ? r[k].n : 1), r[k].max);
    for (int k = 0; k < 4; k++)
        printf("@FLASHBENCH %-18s n %d  min %lld us  avg %lld us  max %lld us\n", m[k].what, m[k].n, m[k].min,
               m[k].sum / (m[k].n ? m[k].n : 1), m[k].max);
    printf("@FLASHBENCH auto-suspend %s, yield during erase %s\n",
#ifdef CONFIG_SPI_FLASH_AUTO_SUSPEND
           "on",
#else
           "off",
#endif
#ifdef CONFIG_SPI_FLASH_YIELD_DURING_ERASE
           "on"
#else
           "off"
#endif
    );
}

// ----- the core dump (ESP-IDF's, on the coredump partition after a panic or a watchdog) -----

#if __has_include("esp_core_dump.h") && defined(CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH)
#include "esp_core_dump.h"
#include "cdinfo.h"
#include "mbedtls/base64.h"

static void cmd_coredump(const char *a, const char *b)
{
    size_t addr = 0, size = 0;
    if (a && !strcmp(a, "erase")) { printf("@OK coredump erase %d\n", esp_core_dump_image_erase()); return; }
    const esp_partition_t *cp = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, NULL);
    uint32_t len = 0;
    if (!cp || esp_partition_read(cp, 0, &len, 4) != ESP_OK || len < 64 || len > cp->size) { printf("@CD none\n"); return; }
    addr = cp->address; size = len;
    cdinfo_t cd;                           // (not esp_core_dump_get_summary: cdinfo.h says why)
    cdinfo_status_t st = cdinfo_read(&cd);
    static const char *const W[] = { "none", "damaged or incomplete", "another firmware's", "whole, this firmware's" };
    if (st == CDINFO_OK || st == CDINFO_OTHER_FW)
        printf("@CD task tcb 0x%08lx%s sha %s (%s)\n", (unsigned long)cd.tcb, cd.isr ? " (in an interrupt)" : "", cd.sha, W[st]);
    else printf("@CD task ? sha ? (%s)\n", W[st]);
    if (a && !strcmp(a, "info")) return;
    printf("@CD begin %u\n", (unsigned)size);
    uint8_t raw[384];
    unsigned char line[520];
    for (size_t off = 0; off < size; off += sizeof raw) {
        size_t n = size - off < sizeof raw ? size - off : sizeof raw, o = 0;
        if (esp_flash_read(NULL, raw, addr + off, n) != ESP_OK) { printf("@CD error at %u\n", (unsigned)off); return; }
        mbedtls_base64_encode(line, sizeof line, &o, raw, n);
        line[o] = 0;
        printf("@CD %s\n", line);
        if ((off / sizeof raw) % 16 == 15) vTaskDelay(1);    // (the USB serial's FIFO drains)
    }
    printf("@CD end\n");
}
#else
static void cmd_coredump(const char *a, const char *b) { printf("@CD none (core dumps are off in this build)\n"); }
#endif

void hwinfo_init(void)
{
    fig_console_add("coredump", cmd_coredump);
    fig_console_add("flash", cmd_flash);
    fig_console_add("i2c", cmd_i2c);
    fig_console_add("rtc", cmd_rtc);
    fig_console_add("flashbench", cmd_flashbench);
}
#else
void hwinfo_init(void) {}
#endif
