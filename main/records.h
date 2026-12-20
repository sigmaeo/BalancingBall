#pragma once

#include "game.h"
#include "driver/i2c_master.h"
#include <stdint.h>
#include <time.h>

enum { RECORDS_PER_LEVEL = 5 };
typedef struct {
    uint32_t milliseconds, date, clock; // YYYYMMDD and HHMMSS (local time)
    uint8_t difficulty;
    uint8_t reserved[3];
} record_t;

void records_init(i2c_master_bus_handle_t bus);
const record_t *records_for_level(int level);
int records_add(int level, uint32_t milliseconds, int difficulty);
game_settings_t records_settings(void);
bool records_save_settings(game_settings_t settings);
bool records_set_clock(const struct tm *date);
bool records_get_clock(struct tm *date);
