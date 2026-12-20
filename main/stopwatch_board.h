#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"

enum { SCREEN_SIZE = 466 };

typedef struct {
    bool yellow_pressed;
    bool blue_pressed;
    bool touching;
    int touch_x, touch_y;
} stopwatch_input_t;

esp_err_t stopwatch_board_init(void);
stopwatch_input_t stopwatch_read_input(void);
bool stopwatch_read_motion(float *right, float *down, float *normal);
i2c_master_bus_handle_t stopwatch_bus(void);
esp_err_t stopwatch_speaker_enable(bool enable);
esp_err_t stopwatch_draw_frame(const uint16_t *pixels);
esp_err_t stopwatch_draw_region(const uint16_t *pixels, int left, int top, int right, int bottom);
