#include "records.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

enum { RTC_ADDRESS = 0x32, RTC_SECONDS = 0x10, RTC_FLAGS = 0x1d, RTC_CONTROL = 0x1e };
enum { ORIGINAL_LEVEL_COUNT = 5 };
static const char *TAG = "records";
static i2c_master_dev_handle_t rtc;
static nvs_handle_t nvs;
static bool storage_ready;
static game_settings_t settings = {35, BIRD_ATTENTION_MIN, ENGLISH};
static record_t scores[LEVEL_COUNT][RECORDS_PER_LEVEL];

static bool rtc_read(uint8_t reg, uint8_t *bytes, size_t count)
{
    return rtc && i2c_master_transmit_receive(rtc, &reg, 1, bytes, count, 10) == ESP_OK;
}

static bool rtc_write(uint8_t reg, uint8_t value)
{
    const uint8_t data[] = {reg, value};
    return rtc && i2c_master_transmit(rtc, data, sizeof(data), 10) == ESP_OK;
}

static int decode_bcd(uint8_t byte)
{
    if ((byte & 15) > 9 || (byte >> 4) > 9) return -1;
    return (byte >> 4) * 10 + (byte & 15);
}

static uint8_t encode_bcd(int value)
{
    return (value / 10) << 4 | (value % 10);
}

static bool valid_calendar(const struct tm *t)
{
    const int month_days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (t->tm_year < 100 || t->tm_year > 199 || t->tm_mon < 0 || t->tm_mon > 11) return false;
    const int days = month_days[t->tm_mon] + (t->tm_mon == 1 && t->tm_year % 4 == 0);
    return t->tm_mday >= 1 && t->tm_mday <= days &&
           t->tm_hour >= 0 && t->tm_hour < 24 && t->tm_min >= 0 && t->tm_min < 60 &&
           t->tm_sec >= 0 && t->tm_sec < 60;
}

bool records_get_clock(struct tm *date)
{
    uint8_t flags, data[7], seconds;
    if (!rtc_read(RTC_FLAGS, &flags, 1) || (flags & 2)) return false;
    if (!rtc_read(RTC_SECONDS, data, sizeof(data)) || !rtc_read(RTC_SECONDS, &seconds, 1)) return false;
    if (data[0] != seconds && !rtc_read(RTC_SECONDS, data, sizeof(data))) return false;
    *date = (struct tm){
        .tm_sec = decode_bcd(data[0] & 0x7f), .tm_min = decode_bcd(data[1] & 0x7f),
        .tm_hour = decode_bcd(data[2] & 0x3f), .tm_mday = decode_bcd(data[4] & 0x3f),
        .tm_mon = decode_bcd(data[5] & 0x1f) - 1, .tm_year = decode_bcd(data[6]) + 100,
    };
    return valid_calendar(date);
}

bool records_set_clock(const struct tm *date)
{
    if (!valid_calendar(date)) return false;
    struct tm with_weekday = *date;
    mktime(&with_weekday);
    const uint8_t packet[] = {
        RTC_SECONDS, encode_bcd(date->tm_sec), encode_bcd(date->tm_min), encode_bcd(date->tm_hour),
        1 << with_weekday.tm_wday, encode_bcd(date->tm_mday), encode_bcd(date->tm_mon + 1),
        encode_bcd(date->tm_year - 100),
    };
    uint8_t control;
    if (!rtc_read(RTC_CONTROL, &control, 1) || !rtc_write(RTC_CONTROL, control | 0x40)) return false;
    const bool written = i2c_master_transmit(rtc, packet, sizeof(packet), 10) == ESP_OK;
    const bool started = rtc_write(RTC_CONTROL, control & ~0x40);
    return written && started && rtc_write(RTC_FLAGS, 0);
}

void records_init(i2c_master_bus_handle_t bus)
{
    esp_err_t result = nvs_flash_init();
    if (result == ESP_OK) result = nvs_open("balancing_ball", NVS_READWRITE, &nvs);
    storage_ready = result == ESP_OK;
    if (storage_ready) {
        uint8_t options[3];
        size_t options_size = sizeof(options);
        if (nvs_get_blob(nvs, "options1", options, &options_size) == ESP_OK && options_size == sizeof(options)) {
            if (options[0] <= 100) settings.difficulty = options[0];
            if (options[1] >= BIRD_ATTENTION_MIN && options[1] <= BIRD_ATTENTION_MAX) settings.bird_attention = options[1];
            if (options[2] < LANGUAGE_COUNT) settings.language = options[2];
        } else {
            uint8_t difficulty;
            if (nvs_get_u8(nvs, "difficulty", &difficulty) == ESP_OK && difficulty <= 100) settings.difficulty = difficulty;
        }
        memset(scores, 0, sizeof(scores));
        size_t size = sizeof(scores);
        const size_t original_size = ORIGINAL_LEVEL_COUNT * sizeof(scores[0]);
        if (nvs_get_blob(nvs, "scores1", scores, &size) != ESP_OK ||
            (size != original_size && size != sizeof(scores))) {
            memset(scores, 0, sizeof(scores));
        }
    } else {
        ESP_LOGW(TAG, "Score storage unavailable: %s", esp_err_to_name(result));
    }

    const i2c_device_config_t config = {.device_address = RTC_ADDRESS, .scl_speed_hz = 100000};
    if (i2c_master_bus_add_device(bus, &config, &rtc) != ESP_OK) return;
    struct tm date;
    if (!records_get_clock(&date)) {
        const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                     "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        char month[4];
        int year, day, h, m, s;
        if (sscanf(__DATE__ " " __TIME__, "%3s%d%d%d:%d:%d", month, &day, &year, &h, &m, &s) != 6) return;
        int index = 0;
        while (index < 12 && strcmp(month, months[index])) ++index;
        date = (struct tm){.tm_year = year - 1900, .tm_mon = index, .tm_mday = day,
                           .tm_hour = h, .tm_min = m, .tm_sec = s};
        if (!records_set_clock(&date)) {
            ESP_LOGW(TAG, "Clock unavailable");
            return;
        }
        ESP_LOGI(TAG, "RTC initialized from the firmware build time");
    }
    ESP_LOGI(TAG, "RTC %04d-%02d-%02d %02d:%02d:%02d", date.tm_year + 1900, date.tm_mon + 1,
             date.tm_mday, date.tm_hour, date.tm_min, date.tm_sec);
}

const record_t *records_for_level(int level)
{
    return scores[level];
}

int records_add(int level, uint32_t milliseconds, int level_difficulty)
{
    struct tm now;
    record_t entry = {.milliseconds = milliseconds ? milliseconds : 1, .difficulty = level_difficulty};
    if (records_get_clock(&now)) {
        entry.date = (now.tm_year + 1900) * 10000 + (now.tm_mon + 1) * 100 + now.tm_mday;
        entry.clock = now.tm_hour * 10000 + now.tm_min * 100 + now.tm_sec;
    }
    record_t *list = scores[level];
    int place = 0;
    while (place < RECORDS_PER_LEVEL && list[place].milliseconds &&
           list[place].milliseconds <= entry.milliseconds) ++place;
    if (place == RECORDS_PER_LEVEL) return 0;
    memmove(list + place + 1, list + place, (RECORDS_PER_LEVEL - place - 1) * sizeof(*list));
    list[place] = entry;
    if (!storage_ready || nvs_set_blob(nvs, "scores1", scores, sizeof(scores)) != ESP_OK ||
        nvs_commit(nvs) != ESP_OK) return -1;
    return place + 1;
}

game_settings_t records_settings(void)
{
    return settings;
}

bool records_save_settings(game_settings_t value)
{
    if (settings.difficulty == value.difficulty && settings.bird_attention == value.bird_attention &&
        settings.language == value.language) return true;
    const uint8_t options[] = {value.difficulty, value.bird_attention, value.language};
    if (!storage_ready || nvs_set_blob(nvs, "options1", options, sizeof(options)) != ESP_OK ||
        nvs_commit(nvs) != ESP_OK) return false;
    settings = value;
    return true;
}
