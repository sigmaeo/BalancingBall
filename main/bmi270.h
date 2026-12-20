#pragma once

#include "driver/i2c_master.h"

esp_err_t bmi270_start(i2c_master_bus_handle_t bus);
bool bmi270_read_motion(float *x, float *y, float *z);
