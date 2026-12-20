#include "bmi270.h"
#include "bmi270_config.h"

#include <string.h>

#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

enum {
    DEVICE_ADDRESS = 0x68, CHIP_ID = 0x00, BMI270_ID = 0x24,
    MOTION_DATA = 0x0c, INTERNAL_STATUS = 0x21, ACCEL_CONF = 0x40, ACCEL_RANGE = 0x41,
    GYRO_CONF = 0x42, GYRO_RANGE = 0x43,
    INIT_CTRL = 0x59, INIT_ADDR = 0x5b, INIT_DATA = 0x5e,
    POWER_CONF = 0x7c, POWER_CTRL = 0x7d, COMMAND = 0x7e,
    SOFT_RESET = 0xb6, MOTION_ENABLE = 0x06, CHUNK_BYTES = 32,
};

static const char *TAG = "bmi270";
static i2c_master_dev_handle_t imu;
static bool ready;

static esp_err_t read_regs(uint8_t reg, uint8_t *data, size_t count)
{
    return i2c_master_transmit_receive(imu, &reg, 1, data, count, 8);
}

static esp_err_t write_reg(uint8_t reg, uint8_t value)
{
    const uint8_t data[] = {reg, value};
    return i2c_master_transmit(imu, data, sizeof(data), 15);
}

esp_err_t bmi270_start(i2c_master_bus_handle_t bus)
{
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = DEVICE_ADDRESS,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &config, &imu), TAG, "I2C device");
    uint8_t id;
    ESP_RETURN_ON_ERROR(read_regs(CHIP_ID, &id, 1), TAG, "read chip ID");
    ESP_RETURN_ON_FALSE(id == BMI270_ID, ESP_ERR_INVALID_RESPONSE, TAG, "unexpected chip ID 0x%02x", id);
    ESP_RETURN_ON_ERROR(write_reg(COMMAND, SOFT_RESET), TAG, "soft reset");
    vTaskDelay(pdMS_TO_TICKS(5));
    ESP_RETURN_ON_ERROR(write_reg(POWER_CONF, 0), TAG, "disable advanced power save");
    vTaskDelay(pdMS_TO_TICKS(2));
    ESP_RETURN_ON_ERROR(write_reg(INIT_CTRL, 0), TAG, "prepare configuration load");

    // Bosch's initialization address is in 16-bit words, with four low address bits.
    for (size_t offset = 0; offset < sizeof(bmi270_config); offset += CHUNK_BYTES) {
        const unsigned word = offset / 2;
        const uint8_t address[] = {INIT_ADDR, word & 0x0f, word >> 4};
        const size_t remaining = sizeof(bmi270_config) - offset;
        const size_t count = remaining < CHUNK_BYTES ? remaining : CHUNK_BYTES;
        uint8_t packet[CHUNK_BYTES + 1] = {INIT_DATA};
        memcpy(packet + 1, bmi270_config + offset, count);
        ESP_RETURN_ON_ERROR(i2c_master_transmit(imu, address, sizeof(address), 15), TAG, "configuration address");
        ESP_RETURN_ON_ERROR(i2c_master_transmit(imu, packet, count + 1, 15), TAG, "configuration data");
    }

    ESP_RETURN_ON_ERROR(write_reg(INIT_CTRL, 1), TAG, "complete configuration load");
    vTaskDelay(pdMS_TO_TICKS(150));
    uint8_t status;
    ESP_RETURN_ON_ERROR(read_regs(INTERNAL_STATUS, &status, 1), TAG, "read initialization status");
    ESP_RETURN_ON_FALSE((status & 0x0f) == 1, ESP_ERR_INVALID_RESPONSE, TAG, "initialization status 0x%02x", status);
    ESP_RETURN_ON_ERROR(write_reg(ACCEL_CONF, 0xa8), TAG, "accelerometer 100 Hz");
    ESP_RETURN_ON_ERROR(write_reg(ACCEL_RANGE, 0), TAG, "accelerometer +/-2g");
    ESP_RETURN_ON_ERROR(write_reg(GYRO_CONF, 0xe8), TAG, "gyroscope 100 Hz");
    ESP_RETURN_ON_ERROR(write_reg(GYRO_RANGE, 1), TAG, "gyroscope +/-1000 dps");
    ESP_RETURN_ON_ERROR(write_reg(POWER_CTRL, MOTION_ENABLE), TAG, "enable motion sensors");
    vTaskDelay(pdMS_TO_TICKS(55));
    ready = true;
    ESP_LOGI(TAG, "Accelerometer and gyroscope ready at 100 Hz");
    return ESP_OK;
}

static int16_t signed_word(const uint8_t *bytes)
{
    return (int16_t)((uint16_t)bytes[1] << 8 | bytes[0]);
}

bool bmi270_read_motion(float *x, float *y, float *z)
{
    uint8_t bytes[6];
    if (!ready || read_regs(MOTION_DATA, bytes, sizeof(bytes)) != ESP_OK) return false;
    *x = signed_word(bytes) * (1.0f / 16384);
    *y = signed_word(bytes + 2) * (1.0f / 16384);
    *z = signed_word(bytes + 4) * (1.0f / 16384);
    return true;
}
