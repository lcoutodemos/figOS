// Common to the two 466 px CO5300 boards: SPI2, TE, sleep/wake and the console's input playback.
#pragma once
#include "driver/gpio.h"
#include "esp_lcd_co5300.h"

typedef struct {
    gpio_num_t clk, data[4], cs, rst, te;
    int mhz;
    const co5300_lcd_init_cmd_t *init;
    int ninit;
    struct { gpio_num_t pin; int active; } wake[3];  // bottom, top, touch
    const gpio_num_t *keep;
    int nkeep;
} round_board_t;

void round_display_init(const round_board_t *config);
void round_input_init(void);
bool round_button_injected(int button);
bool board_touch_read(int *x, int *y);  // the board's physical touch, after any console gesture
