#include "stopwatch_board.h"
#include "bmi270.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_panel_io.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

// M5Stack StopWatch C152, https://docs.m5stack.com/en/core/StopWatch
enum {
    OLED_CS = 39, OLED_SCLK = 40, OLED_D0 = 41, OLED_D1 = 42, OLED_D2 = 46, OLED_D3 = 45,
    I2C_SDA = 47, I2C_SCL = 48, TOUCH_INT = 13, KEY_YELLOW = 2, KEY_BLUE = 1,
    PMIC_ADDRESS = 0x6e, IO_EXPANDER_ADDRESS = 0x4f, TOUCH_ADDRESS = 0x15,
    PMIC_POWER = 0x06, PMIC_I2C = 0x09, PMIC_WATCHDOG = 0x0a,
    PMIC_3V3_RAILS = (1 << 2) | (1 << 1),
    IO_MODE = 0x03, IO_OUTPUT = 0x05, IO_DRIVE = 0x13, IO_I2C = 0x23,
    IO_TOUCH_RESET = 1 << (4 - 1), IO_OLED_RESET = 1 << (5 - 1), IO_OLED_POWER = 1 << (8 - 1),
    IO_AUDIO_POWER = 1 << (3 - 1), IO_AMP_ENABLE = 1 << (10 - 9),
    CST_TOUCH_COUNT = 0x02, CST_IRQ_CONTROL = 0xfa, CST_IRQ_MOTION = 0x70,
    CO5300_WRITE_COMMAND = 0x02, CO5300_WRITE_PIXELS = 0x32, CO5300_RAM_CONTINUE = 0x3c,
    OLED_COLUMN_OFFSET = 6, STRIP_ROWS = 32, STRIP_BYTES = SCREEN_SIZE * STRIP_ROWS * sizeof(uint16_t),
};

typedef struct {
    bool raw, stable;
    int64_t changed_at;
} button_t;

static const char *TAG = "stopwatch_board";
static esp_lcd_panel_io_handle_t oled;
static SemaphoreHandle_t oled_done;
static uint16_t *dma_strip;
static i2c_master_dev_handle_t touch;
static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t io_expander;
static button_t yellow, blue;
static QueueHandle_t button_presses;
static portMUX_TYPE touch_lock = portMUX_INITIALIZER_UNLOCKED;
static bool touch_irq, touching;
static int touch_x, touch_y;
static int64_t last_touch_read;

static esp_err_t write_reg(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t value)
{
    const uint8_t bytes[] = {reg, value};
    return i2c_master_transmit(dev, bytes, sizeof(bytes), 12);
}

static esp_err_t update_reg(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t mask, uint8_t bits)
{
    uint8_t value;
    esp_err_t result = i2c_master_transmit_receive(dev, &reg, 1, &value, 1, 12);
    if (result != ESP_OK) return result;
    return write_reg(dev, reg, (value & (uint8_t)~mask) | (bits & mask));
}

static esp_err_t i2c_device(i2c_master_bus_handle_t bus, int address, i2c_master_dev_handle_t *dev)
{
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = 100000,
    };
    return i2c_master_bus_add_device(bus, &config, dev);
}

static esp_err_t wake_power_device(i2c_master_dev_handle_t dev, uint8_t reg)
{
    // A sleeping controller can NACK the first transaction while it wakes.
    esp_err_t result = ESP_FAIL;
    for (int attempt = 0; attempt < 3; ++attempt) {
        result = write_reg(dev, reg, 0);
        if (result == ESP_OK) return ESP_OK;
        vTaskDelay(pdMS_TO_TICKS(8));
    }
    return result;
}

static esp_err_t start_power_and_touch_bus(void)
{
    const i2c_master_bus_config_t config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = I2C_SDA,
        .scl_io_num = I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&config, &bus), TAG, "system I2C");
    i2c_master_dev_handle_t pmic, io;
    ESP_RETURN_ON_ERROR(i2c_device(bus, PMIC_ADDRESS, &pmic), TAG, "M5PM1 device");
    ESP_RETURN_ON_ERROR(wake_power_device(pmic, PMIC_I2C), TAG, "M5PM1 wake");
    ESP_RETURN_ON_ERROR(write_reg(pmic, PMIC_WATCHDOG, 0), TAG, "M5PM1 default watchdog");
    ESP_RETURN_ON_ERROR(update_reg(pmic, PMIC_POWER, PMIC_3V3_RAILS, PMIC_3V3_RAILS), TAG, "M5PM1 3.3V rails");
    ESP_RETURN_ON_ERROR(i2c_device(bus, IO_EXPANDER_ADDRESS, &io), TAG, "M5IOE1 device");
    io_expander = io;
    ESP_RETURN_ON_ERROR(wake_power_device(io, IO_I2C), TAG, "M5IOE1 wake");

    const uint8_t reset = IO_TOUCH_RESET | IO_OLED_RESET;
    const uint8_t outputs = reset | IO_OLED_POWER | IO_AUDIO_POWER;
    ESP_RETURN_ON_ERROR(update_reg(io, IO_OUTPUT, outputs, IO_OLED_POWER | IO_AUDIO_POWER), TAG, "power and reset levels");
    ESP_RETURN_ON_ERROR(update_reg(io, IO_DRIVE, outputs, 0), TAG, "M5IOE1 push-pull");
    ESP_RETURN_ON_ERROR(update_reg(io, IO_MODE, outputs, outputs), TAG, "M5IOE1 output mode");
    ESP_RETURN_ON_ERROR(update_reg(io, IO_OUTPUT + 1, IO_AMP_ENABLE, 0), TAG, "speaker muted");
    ESP_RETURN_ON_ERROR(update_reg(io, IO_DRIVE + 1, IO_AMP_ENABLE, 0), TAG, "speaker push-pull");
    ESP_RETURN_ON_ERROR(update_reg(io, IO_MODE + 1, IO_AMP_ENABLE, IO_AMP_ENABLE), TAG, "speaker output mode");
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_RETURN_ON_ERROR(update_reg(io, IO_OUTPUT, reset, reset), TAG, "release OLED and touch resets");
    vTaskDelay(pdMS_TO_TICKS(90));
    ESP_RETURN_ON_ERROR(i2c_device(bus, TOUCH_ADDRESS, &touch), TAG, "CST820B device");
    const esp_err_t imu_status = bmi270_start(bus);
    if (imu_status != ESP_OK) {
        ESP_LOGW(TAG, "BMI270 unavailable (%s)", esp_err_to_name(imu_status));
    }
    return ESP_OK;
}

static bool transfer_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *event, void *context)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)context, &woken);
    return woken == pdTRUE;
}

static int co5300_command(uint8_t opcode, uint8_t command)
{
    return ((int)opcode << 24) | ((int)command << 8);
}

static esp_err_t oled_command(uint8_t command, const uint8_t *params, size_t count)
{
    return esp_lcd_panel_io_tx_param(oled, co5300_command(CO5300_WRITE_COMMAND, command), params, count);
}

static esp_err_t start_oled(void)
{
    const spi_bus_config_t bus = {
        .sclk_io_num = OLED_SCLK,
        .data0_io_num = OLED_D0,
        .data1_io_num = OLED_D1,
        .data2_io_num = OLED_D2,
        .data3_io_num = OLED_D3,
        .data4_io_num = -1,
        .data5_io_num = -1,
        .data6_io_num = -1,
        .data7_io_num = -1,
        .flags = SPICOMMON_BUSFLAG_QUAD,
        .max_transfer_sz = STRIP_BYTES,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO), TAG, "AMOLED QSPI bus");
    dma_strip = spi_bus_dma_memory_alloc(SPI2_HOST, STRIP_BYTES, MALLOC_CAP_INTERNAL);
    oled_done = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(dma_strip != NULL && oled_done != NULL, ESP_ERR_NO_MEM, TAG, "AMOLED transfer buffer");
    const esp_lcd_panel_io_spi_config_t io = {
        .cs_gpio_num = OLED_CS,
        .dc_gpio_num = -1,
        .spi_mode = 0,
        .pclk_hz = 80 * 1000 * 1000,
        .trans_queue_depth = 1,
        .on_color_trans_done = transfer_done,
        .user_ctx = oled_done,
        .lcd_cmd_bits = 32,
        .lcd_param_bits = 8,
        .flags.quad_mode = true,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi(SPI2_HOST, &io, &oled), TAG, "CO5300 panel I/O");

    // C152 register sequence follows M5GFX's Panel_StopWatch, plus RGB565 format.
    // https://github.com/m5stack/M5GFX/blob/master/src/M5GFX.cpp
    ESP_RETURN_ON_ERROR(oled_command(LCD_CMD_SLPOUT, NULL, 0), TAG, "CO5300 sleep out");
    vTaskDelay(pdMS_TO_TICKS(150));
    const struct { uint8_t command, count, data[2]; } settings[] = {
        {0xc4, 1, {0x80}}, {0x35, 1, {0x80}}, {0x44, 2, {0x01, 0xd2}},
        {0x53, 1, {0x20}}, {LCD_CMD_INVOFF, 0, {0}}, {LCD_CMD_MADCTL, 1, {0}},
        {LCD_CMD_COLMOD, 1, {0x55}}, {0x51, 1, {0xa0}},
    };
    for (size_t i = 0; i < sizeof(settings) / sizeof(settings[0]); ++i) {
        ESP_RETURN_ON_ERROR(oled_command(settings[i].command, settings[i].data, settings[i].count),
                            TAG, "CO5300 register 0x%02x", settings[i].command);
    }
    return ESP_OK;
}

static void touch_interrupt(void *unused)
{
    portENTER_CRITICAL_ISR(&touch_lock);
    touch_irq = true;
    portEXIT_CRITICAL_ISR(&touch_lock);
}

static esp_err_t start_inputs(void)
{
    const gpio_config_t input = {
        .pin_bit_mask = (1ULL << KEY_YELLOW) | (1ULL << KEY_BLUE) | (1ULL << TOUCH_INT),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&input), TAG, "buttons and touch interrupt pin");
    yellow.raw = yellow.stable = gpio_get_level(KEY_YELLOW) == 0;
    blue.raw = blue.stable = gpio_get_level(KEY_BLUE) == 0;
    ESP_RETURN_ON_ERROR(gpio_install_isr_service(0), TAG, "GPIO interrupt service");
    ESP_RETURN_ON_ERROR(gpio_set_intr_type(TOUCH_INT, GPIO_INTR_NEGEDGE), TAG, "touch interrupt type");
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(TOUCH_INT, touch_interrupt, NULL), TAG, "touch interrupt");
    if (write_reg(touch, CST_IRQ_CONTROL, CST_IRQ_MOTION) != ESP_OK) {
        ESP_LOGW(TAG, "CST820B motion configuration unavailable; using controller defaults");
    }
    return ESP_OK;
}

static bool button_pressed(button_t *button, int pin, int64_t now)
{
    const bool down = gpio_get_level(pin) == 0;
    if (down != button->raw) {
        button->raw = down;
        button->changed_at = now;
    }
    if (down == button->stable || now - button->changed_at < 20000) return false;
    button->stable = down;
    return down;
}

static void poll_buttons(void *unused)
{
    TickType_t next = xTaskGetTickCount();
    while (true) {
        const int64_t now = esp_timer_get_time();
        const uint8_t pressed = (button_pressed(&yellow, KEY_YELLOW, now) ? 1 : 0) |
                                (button_pressed(&blue, KEY_BLUE, now) ? 2 : 0);
        if (pressed) xQueueSend(button_presses, &pressed, 0);
        vTaskDelayUntil(&next, pdMS_TO_TICKS(5));
    }
}

static void read_touch(int64_t now)
{
    portENTER_CRITICAL(&touch_lock);
    const bool interrupted = touch_irq;
    touch_irq = false;
    portEXIT_CRITICAL(&touch_lock);
    if (!interrupted && !touching && gpio_get_level(TOUCH_INT) != 0) return;

    const uint8_t reg = CST_TOUCH_COUNT;
    uint8_t data[5];
    if (i2c_master_transmit_receive(touch, &reg, 1, data, sizeof(data), 5) != ESP_OK) {
        if (now - last_touch_read > 90000) touching = false;
        return;
    }
    last_touch_read = now;
    const int count = data[0] & 0x0f;
    const int x = (data[1] & 0x0f) << 8 | data[2];
    const int y = (data[3] & 0x0f) << 8 | data[4];
    const int event = data[1] >> 6;
    touching = count == 1 && (event == 0 || event == 2) && x <= SCREEN_SIZE && y <= SCREEN_SIZE;
    if (x < SCREEN_SIZE && y < SCREEN_SIZE && (count || event == 1)) {
        touch_x = x;
        touch_y = y;
    }
}

esp_err_t stopwatch_board_init(void)
{
    ESP_RETURN_ON_ERROR(start_power_and_touch_bus(), TAG, "C152 power and I2C setup");
    ESP_RETURN_ON_ERROR(start_inputs(), TAG, "C152 input setup");
    ESP_RETURN_ON_ERROR(start_oled(), TAG, "CO5300 setup");
    button_presses = xQueueCreate(8, sizeof(uint8_t));
    ESP_RETURN_ON_FALSE(button_presses, ESP_ERR_NO_MEM, TAG, "button queue");
    ESP_RETURN_ON_FALSE(xTaskCreate(poll_buttons, "keys", 2048, NULL, 6, NULL) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "button sampling");
    return ESP_OK;
}

stopwatch_input_t stopwatch_read_input(void)
{
    uint8_t pressed = 0;
    xQueueReceive(button_presses, &pressed, 0);
    read_touch(esp_timer_get_time());
    return (stopwatch_input_t){
        .yellow_pressed = pressed & 1,
        .blue_pressed = pressed & 2,
        .touching = touching,
        .touch_x = touch_x,
        .touch_y = touch_y,
    };
}

bool stopwatch_read_motion(float *right, float *down, float *normal)
{
    float x, y, z;
    if (!bmi270_read_motion(&x, &y, &z)) return false;
    // The C152 screen axes are the sensor's Y and X axes, as in StopWatch FluidBox.
    // An accelerometer reads the support force, opposite to the apparent down direction.
    *right = -y;
    *down = -x;
    *normal = z < 0 ? -z : z;
    return true;
}

i2c_master_bus_handle_t stopwatch_bus(void)
{
    return bus;
}

esp_err_t stopwatch_speaker_enable(bool enable)
{
    return update_reg(io_expander, IO_OUTPUT + 1, IO_AMP_ENABLE, enable ? IO_AMP_ENABLE : 0);
}

esp_err_t stopwatch_draw_region(const uint16_t *pixels, int left, int top, int right, int bottom)
{
    // Keep an even width and column origin for RGB565 QSPI transfers.
    left &= ~1;
    right = (right + 1) & ~1;
    const int first_column = OLED_COLUMN_OFFSET + left, last_column = OLED_COLUMN_OFFSET + right - 1;
    const int last_row = bottom - 1;
    const uint8_t columns[] = {first_column >> 8, first_column, last_column >> 8, last_column};
    const uint8_t rows[] = {top >> 8, top, last_row >> 8, last_row};
    ESP_RETURN_ON_ERROR(oled_command(LCD_CMD_CASET, columns, sizeof(columns)), TAG, "CO5300 columns");
    ESP_RETURN_ON_ERROR(oled_command(LCD_CMD_RASET, rows, sizeof(rows)), TAG, "CO5300 rows");

    const int width = right - left;
    const size_t row_bytes = width * sizeof(*pixels);
    for (int row = top; row < bottom; row += STRIP_ROWS) {
        const int remaining = bottom - row;
        const int count = remaining < STRIP_ROWS ? remaining : STRIP_ROWS;
        const uint16_t *source = pixels + row * SCREEN_SIZE + left;
        const size_t bytes = count * row_bytes;
        if (width == SCREEN_SIZE) {
            memcpy(dma_strip, source, bytes);
        } else {
            for (int i = 0; i < count; ++i) {
                memcpy(dma_strip + i * width, source + i * SCREEN_SIZE, row_bytes);
            }
        }
        const uint8_t command = row == top ? LCD_CMD_RAMWR : CO5300_RAM_CONTINUE;
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_color(oled, co5300_command(CO5300_WRITE_PIXELS, command), dma_strip, bytes),
                            TAG, "CO5300 pixel transfer");
        ESP_RETURN_ON_FALSE(xSemaphoreTake(oled_done, pdMS_TO_TICKS(100)) == pdTRUE,
                            ESP_ERR_TIMEOUT, TAG, "CO5300 DMA completion");
    }
    static bool display_on;
    if (!display_on) {
        ESP_RETURN_ON_ERROR(oled_command(LCD_CMD_DISPON, NULL, 0), TAG, "AMOLED on");
        display_on = true;
    }
    return ESP_OK;
}

esp_err_t stopwatch_draw_frame(const uint16_t *pixels)
{
    return stopwatch_draw_region(pixels, 0, 0, SCREEN_SIZE, SCREEN_SIZE);
}
