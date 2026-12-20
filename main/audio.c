#include "audio.h"
#include "stopwatch_board.h"

#include <math.h>
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

enum { SAMPLE_RATE = 16000, CHUNK = 192 };
static const char *TAG = "audio";
static QueueHandle_t sounds;
static i2s_chan_handle_t output;
extern const int16_t win_start[] asm("_binary_fanfare_pcm_start");
extern const int16_t win_end[] asm("_binary_fanfare_pcm_end");
extern const int16_t impact_start[] asm("_binary_aufprall_pcm_start");
extern const int16_t impact_end[] asm("_binary_aufprall_pcm_end");
extern const int16_t pop_start[] asm("_binary_baeng_pcm_start");
extern const int16_t pop_end[] asm("_binary_baeng_pcm_end");

static float page_sample(int i, uint32_t *random, float *smooth)
{
    const float t = (float)i / SAMPLE_RATE;
    *random = *random * 1664525u + 1013904223u;
    const float noise = (float)(*random >> 16) / 32768 - 1;
    *smooth = 0.79f * *smooth + 0.21f * noise;
    const float curl = fmaxf(0, 1 - fabsf(t - 0.073f) / 0.073f);
    const float flick = fmaxf(0, 1 - fabsf(t - 0.154f) / 0.026f);
    const float settle = fmaxf(0, 1 - fabsf(t - 0.191f) / 0.017f);
    return (3300 * curl + 2500 * flick) * (noise - *smooth) +
           4400 * (curl + settle * 0.68f) * *smooth;
}

static void audio_worker(void *arg)
{
    static int16_t pcm[CHUNK * 2];
    sound_t sound;
    while (xQueueReceive(sounds, &sound, portMAX_DELAY) == pdTRUE) {
        const struct { const int16_t *start, *end; } samples[] = {
            [SOUND_WIN] = {win_start, win_end}, [SOUND_IMPACT] = {impact_start, impact_end},
            [SOUND_POP] = {pop_start, pop_end},
        };
        const int16_t *data = samples[sound].start;
        const int duration = data ? samples[sound].end - data : 3530;
        uint32_t random = 0x785aa534;
        float smooth = 0;
        for (int first = 0; first < duration; first += CHUNK) {
            for (int j = 0; j < CHUNK; ++j) {
                const int i = first + j;
                const int16_t sample = i >= duration ? 0 : data ? data[i] : (int16_t)page_sample(i, &random, &smooth);
                pcm[2 * j] = pcm[2 * j + 1] = sample;
            }
            size_t transferred;
            esp_err_t result = i2s_channel_write(output, pcm, sizeof(pcm), &transferred, 100);
            if (result != ESP_OK) {
                ESP_LOGW(TAG, "I2S transfer failed: %s", esp_err_to_name(result));
                break;
            }
        }
    }
}

esp_err_t audio_init(void)
{
    const i2s_chan_config_t channel = {
        .id = I2S_NUM_0, .role = I2S_ROLE_MASTER, .dma_desc_num = 4,
        .dma_frame_num = CHUNK, .auto_clear_after_cb = true,
    };
    ESP_RETURN_ON_ERROR(i2s_new_channel(&channel, &output, NULL), TAG, "I2S channel");
    const i2s_std_config_t i2s = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = 18, .bclk = 17, .ws = 15, .dout = 21, .din = I2S_GPIO_UNUSED},
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(output, &i2s), TAG, "I2S format");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(output), TAG, "I2S clocks");
    const i2c_device_config_t config = {.device_address = 0x18, .scl_speed_hz = 100000};
    i2c_master_dev_handle_t codec;
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(stopwatch_bus(), &config, &codec), TAG, "ES8311 I2C");
    // ES8311 playback only, Philips I2S slave, 16 bits, 4.096 MHz external MCLK.
    // Register configuration based on Espressif's esp-bsp ES8311 driver (Apache-2.0).
    const uint8_t sequence[][2] = {
        {0x00, 0x1f}, {0x00, 0x00}, {0x00, 0x80},
        {0x01, 0x3f}, {0x02, 0x00}, {0x03, 0x10}, {0x04, 0x10},
        {0x05, 0x00}, {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xff},
        {0x09, 0x0c}, {0x0a, 0x0c}, {0x0d, 0x01}, {0x0e, 0x02},
        {0x12, 0x00}, {0x13, 0x10}, {0x31, 0x00}, {0x32, 0xb0}, {0x37, 0x08},
    };
    for (int i = 0; i < sizeof(sequence) / sizeof(*sequence); ++i) {
        ESP_RETURN_ON_ERROR(i2c_master_transmit(codec, sequence[i], 2, 15), TAG, "ES8311 register %02x", sequence[i][0]);
        if (i == 0) vTaskDelay(pdMS_TO_TICKS(21));
    }
    ESP_RETURN_ON_ERROR(stopwatch_speaker_enable(true), TAG, "speaker amplifier");
    sounds = xQueueCreate(4, sizeof(sound_t));
    ESP_RETURN_ON_FALSE(sounds, ESP_ERR_NO_MEM, TAG, "sound queue");
    if (xTaskCreate(audio_worker, "effects", 3072, NULL, 5, NULL) != pdPASS) {
        vQueueDelete(sounds);
        sounds = NULL;
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "ES8311 playback ready");
    return ESP_OK;
}

void audio_play(sound_t sound)
{
    if (!sounds) return;
    if (sound == SOUND_PAGE) {
        if (!uxQueueMessagesWaiting(sounds)) xQueueSend(sounds, &sound, 0);
    } else if (xQueueSendToFront(sounds, &sound, 0) != pdTRUE) {
        xQueueReset(sounds);
        xQueueSend(sounds, &sound, 0);
    }
}
