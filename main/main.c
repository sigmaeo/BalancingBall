#include "audio.h"
#include "game.h"
#include "records.h"
#include "render.h"
#include "stopwatch_board.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

enum { FRAME_PERIOD = 33000, PHYSICS_PERIOD = 8333 };
static const char *TAG = "balancing";
static screen_t screen = SPLASH;
static course_t course;
static ball_t ball;
static bird_t bird;
static axis_t tilt = {.z = 1};
static uint16_t *pixels, *landscape;
static bool motion_ready, dirty = true;
static int level, scores_level, rank, run_difficulty;
static game_settings_t settings;
static int64_t started_at, paused_at, simulation_time;
static uint32_t elapsed;

typedef struct { int left, top, right, bottom; } region_t;
static region_t play_region;

typedef enum { NO_SLIDER, DIFFICULTY_SLIDER, ATTENTION_SLIDER } slider_t;
typedef struct {
    bool down, blocked;
    slider_t slider;
    int start_x, start_y, end_x, end_y;
} touch_gesture_t;

static void reset_level(void)
{
    course_create(&course, level);
    const int margin = course.bridges ? 55 : 46;
    play_region = (region_t){SCREEN_SIZE, SCREEN_SIZE, 0, 0};
    for (int i = 0; i < course.count; ++i) {
        const float x = 233 + course.center[i].x, y = 233 + course.center[i].y;
        play_region.left = fminf(play_region.left, x - margin);
        play_region.right = fmaxf(play_region.right, x + margin + 1);
        play_region.top = fminf(play_region.top, y - margin);
        play_region.bottom = fmaxf(play_region.bottom, y + margin + 1);
    }
    if (level >= FIRST_BIRD_LEVEL) {
        play_region.left = fminf(play_region.left, 29);
        play_region.right = fmaxf(play_region.right, 437);
        play_region.top = fminf(play_region.top, 72);
        play_region.bottom = fmaxf(play_region.bottom, 394);
    }
    play_region.left = fmaxf(0, play_region.left);
    play_region.right = fminf(SCREEN_SIZE, play_region.right);
    play_region.top = fmaxf(0, play_region.top);
    play_region.bottom = fminf(SCREEN_SIZE, play_region.bottom);
    render_prepare(landscape, &course, level);
    ball_reset(&ball, &course);
    bird_reset(&bird);
    simulation_time = 0;
    elapsed = 0;
    rank = 0;
    dirty = true;
}

static void start_run(int64_t now)
{
    if (!motion_ready) return;
    ball_reset(&ball, &course);
    bird_reset(&bird);
    ball.phase = RUNNING;
    run_difficulty = settings.difficulty;
    started_at = now;
    simulation_time = 0;
    elapsed = 0;
    rank = 0;
    dirty = true;
}

static void save_settings(void)
{
    if (!records_save_settings(settings)) {
        ESP_LOGW(TAG, "Settings could not be saved");
    }
}

static void close_menu(int64_t now)
{
    if (screen == SETTINGS) save_settings();
    if (ball.phase == RUNNING) started_at += now - paused_at;
    screen = PLAYFIELD;
    dirty = true;
}

static void move_level(int direction)
{
    int *selection = screen == SCORES ? &scores_level : &level;
    *selection = (*selection + direction + LEVEL_COUNT) % LEVEL_COUNT;
    if (screen == PLAYFIELD) reset_level();
    audio_play(SOUND_PAGE);
    dirty = true;
}

static slider_t slider_at(int x, int y)
{
    if (x < SLIDER_LEFT - 27 || x > SLIDER_RIGHT + 27) return NO_SLIDER;
    if (abs(y - DIFFICULTY_Y) <= 25) return DIFFICULTY_SLIDER;
    if (y >= ATTENTION_Y - 22 && y <= ATTENTION_Y + 45) return ATTENTION_SLIDER;
    return NO_SLIDER;
}

static void update_slider(slider_t slider, int x)
{
    const float fraction = clampf((x - SLIDER_LEFT) / (float)(SLIDER_RIGHT - SLIDER_LEFT), 0, 1);
    if (slider == DIFFICULTY_SLIDER) {
        const int value = lroundf(fraction * 100);
        if (value == settings.difficulty) return;
        settings.difficulty = value;
    } else {
        const int value = BIRD_ATTENTION_MIN + lroundf(fraction * (BIRD_ATTENTION_MAX - BIRD_ATTENTION_MIN));
        if (value == settings.bird_attention) return;
        settings.bird_attention = value;
    }
    dirty = true;
}

static void input_update(stopwatch_input_t input, int64_t now)
{
    static touch_gesture_t touch;
    if (screen == SPLASH) {
        if (input.blue_pressed || input.yellow_pressed || input.touching) {
            screen = PLAYFIELD;
            touch = (touch_gesture_t){.blocked = input.touching};
            dirty = true;
        }
        return;
    }
    if (input.yellow_pressed) {
        switch (screen) {
        case PLAYFIELD:
            scores_level = level;
            paused_at = now;
            screen = SCORES;
            break;
        case SCORES: screen = SETTINGS; break;
        case SETTINGS: close_menu(now); break;
        default: break;
        }
        touch = (touch_gesture_t){.blocked = input.touching};
        dirty = true;
        return;
    }
    if (input.blue_pressed) {
        if (screen == PLAYFIELD) start_run(now);
        else close_menu(now);
        touch = (touch_gesture_t){.blocked = input.touching};
        return;
    }
    if (touch.blocked) {
        touch.blocked = input.touching;
        return;
    }
    if (input.touching) {
        if (!touch.down) {
            touch = (touch_gesture_t){.down = true, .start_x = input.touch_x, .start_y = input.touch_y};
            if (screen == SETTINGS) touch.slider = slider_at(input.touch_x, input.touch_y);
        }
        touch.end_x = input.touch_x;
        touch.end_y = input.touch_y;
        if (touch.slider != NO_SLIDER) update_slider(touch.slider, input.touch_x);
    } else if (touch.down) {
        const int dx = touch.end_x - touch.start_x, dy = touch.end_y - touch.start_y;
        const bool swipe = abs(dx) >= 38 && abs(dx) > 1.3f * abs(dy);
        const bool tap = abs(dx) < 22 && abs(dy) < 22;
        touch.down = false;
        if (swipe && (screen == SCORES || screen == PLAYFIELD)) {
            move_level(dx < 0 ? 1 : -1);
        } else if (screen == SETTINGS && touch.slider != NO_SLIDER) {
            save_settings();
        } else if (screen == SETTINGS && tap && abs(touch.end_y - LANGUAGE_Y) <= 27 &&
                   touch.end_x >= LANGUAGE_LEFT - 10 && touch.end_x <= LANGUAGE_RIGHT + 10) {
            settings.language = touch.end_x < (LANGUAGE_LEFT + LANGUAGE_RIGHT) / 2 ? GERMAN : ENGLISH;
            save_settings();
            dirty = true;
        } else if (tap && screen == SCORES && abs(touch.end_y - 120) <= 20) {
            if (abs(touch.end_x - 116) <= 26) move_level(-1);
            if (abs(touch.end_x - 350) <= 26) move_level(1);
        }
    }
}

static void advance(int64_t now, int64_t dt)
{
    const bool has_bird = level >= FIRST_BIRD_LEVEL;
    if (screen != PLAYFIELD || (!has_bird && ball.phase != RUNNING && ball.phase != FALLING)) return;
    simulation_time += dt > 160000 ? 160000 : dt;
    while (simulation_time >= PHYSICS_PERIOD) {
        simulation_time -= PHYSICS_PERIOD;
        const phase_t previous = ball.phase;
        const float timestep = PHYSICS_PERIOD * 0.000001f;
        ball_step(&ball, &course, tilt, run_difficulty, timestep);
        if (has_bird) bird_step(&bird, &ball, settings.bird_attention, timestep);
        if (previous == RUNNING) {
            const uint64_t ms = (now - started_at - simulation_time > 0) ?
                                (uint64_t)(now - started_at - simulation_time) / 1000 : 0;
            elapsed = ms < UINT32_MAX ? ms : UINT32_MAX;
        }
        if (ball.phase == WON && previous == RUNNING) {
            rank = records_add(level, elapsed, run_difficulty);
            audio_play(SOUND_WIN);
            ESP_LOGI(TAG, "Finished level %d in %lu ms, rank %d", level + 1, (unsigned long)elapsed, rank);
            break;
        }
        if (ball.phase == FELL && previous == FALLING) {
            audio_play(SOUND_IMPACT);
            break;
        }
        if (ball.phase == POPPED && previous == RUNNING) {
            audio_play(SOUND_POP);
            break;
        }
    }
    dirty = true;
}

static void usb_reply(const char *text)
{
    usb_serial_jtag_write_bytes(text, strlen(text), pdMS_TO_TICKS(100));
}

static void capture_frame(void)
{
    usb_reply("\nRGB565 466 466\n");
    usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(100));
    vTaskDelay(pdMS_TO_TICKS(15));
    const uint8_t *bytes = (const uint8_t *)pixels;
    for (size_t offset = 0; offset < SCREEN_SIZE * SCREEN_SIZE * 2;) {
        const size_t remaining = SCREEN_SIZE * SCREEN_SIZE * 2 - offset;
        const size_t chunk = remaining < 512 ? remaining : 512;
        const int written = usb_serial_jtag_write_bytes(bytes + offset, chunk, pdMS_TO_TICKS(120));
        if (written <= 0) return;
        offset += written;
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(120));
}

static void usb_input(void)
{
    static unsigned used;
    static char command[96];
    char incoming[32];
    const int count = usb_serial_jtag_read_bytes(incoming, sizeof(incoming), 0);
    for (int i = 0; i < count; ++i) {
        const char c = incoming[i];
        if (c != '\n' && c != '\r') {
            if (used < sizeof(command) - 1) command[used++] = c;
            continue;
        }
        if (!used) continue;
        command[used] = '\0';
        used = 0;
        int year, month, day, h, m, s;
        if (strcmp(command, "capture") == 0) {
            capture_frame();
        } else if (strcmp(command, "status") == 0) {
            struct tm date;
            char status[160];
            const bool valid = records_get_clock(&date);
            if (!valid) memset(&date, 0, sizeof(date));
            snprintf(status, sizeof(status),
                     "\nSTATUS screen=%d level=%d motion=%d tilt=%+.3f,%+.3f,%+.3f rtc=%d %04d-%02d-%02d %02d:%02d:%02d\n",
                     screen, level + 1, motion_ready, tilt.x, tilt.y, tilt.z, valid,
                     date.tm_year + 1900, date.tm_mon + 1, date.tm_mday, date.tm_hour, date.tm_min, date.tm_sec);
            usb_reply(status);
        } else if (sscanf(command, "time %d-%d-%d %d:%d:%d", &year, &month, &day, &h, &m, &s) == 6 &&
                   year >= 2000 && year <= 2099 && month >= 1 && month <= 12) {
            const struct tm date = {.tm_year = year - 1900, .tm_mon = month - 1, .tm_mday = day,
                                    .tm_hour = h, .tm_min = m, .tm_sec = s};
            usb_reply(records_set_clock(&date) ? "\nTIME OK\n" : "\nTIME ERROR\n");
        }
    }
}

void app_main(void)
{
    pixels = heap_caps_malloc(SCREEN_SIZE * SCREEN_SIZE * sizeof(*pixels), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    landscape = heap_caps_malloc(SCREEN_SIZE * SCREEN_SIZE * sizeof(*landscape), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!pixels || !landscape) {
        ESP_LOGE(TAG, "Not enough PSRAM for display buffers");
        free(pixels);
        free(landscape);
        return;
    }
    ESP_ERROR_CHECK(stopwatch_board_init());
    records_init(stopwatch_bus());
    settings = records_settings();
    reset_level();
    const char *version = esp_app_get_description()->version;
    render_frame(pixels, landscape, screen, &course, &ball, &bird, tilt, level, elapsed,
                 settings.difficulty, rank, false, &settings, version);
    ESP_ERROR_CHECK(stopwatch_draw_frame(pixels));
    usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 4096, .rx_buffer_size = 256};
    const bool usb_ready = usb_serial_jtag_driver_install(&usb) == ESP_OK;
    const esp_err_t audio_status = audio_init();
    if (audio_status != ESP_OK) ESP_LOGW(TAG, "Sound unavailable: %s", esp_err_to_name(audio_status));
    ESP_LOGI(TAG, "Balancing Ball %s ready", version);

    int64_t previous = esp_timer_get_time(), next_frame = previous;
    int displayed_level = level;
    screen_t displayed_screen = SPLASH;
    phase_t displayed_phase = READY;
    uint32_t displayed_time = 0;
    bool redraw_all = false;
    while (true) {
        const int64_t now = esp_timer_get_time();
        const int64_t dt = now - previous;
        previous = now;
        axis_t sample;
        if (stopwatch_read_motion(&sample.x, &sample.y, &sample.z)) {
            const float length = fmaxf(0.9f, sqrtf(sample.x * sample.x + sample.y * sample.y + sample.z * sample.z));
            const float weight = motion_ready ? clampf(dt / (45000.0f + dt), 0, 1) : 1;
            tilt.x += (sample.x / length - tilt.x) * weight;
            tilt.y += (sample.y / length - tilt.y) * weight;
            tilt.z += (sample.z / length - tilt.z) * weight;
            motion_ready = true;
        }
        advance(now, dt);
        input_update(stopwatch_read_input(), now);
        if (now >= next_frame && (dirty || screen == PLAYFIELD)) {
            const int shown_difficulty = screen == PLAYFIELD && ball.phase != READY ? run_difficulty : settings.difficulty;
            render_frame(pixels, landscape, screen, &course, &ball, &bird, tilt,
                         screen == SCORES ? scores_level : level, elapsed, shown_difficulty,
                         rank, motion_ready, &settings, version);
            const bool partial = !redraw_all && screen == PLAYFIELD && displayed_screen == PLAYFIELD &&
                                 displayed_level == level && displayed_phase == ball.phase &&
                                 ball.phase != FALLING && ball.phase != FELL &&
                                 (ball.phase != POPPED || bird.burst_time > .50f);
            esp_err_t status;
            if (partial) {
                status = stopwatch_draw_region(pixels, play_region.left, play_region.top, play_region.right, play_region.bottom);
                if (status == ESP_OK && elapsed / 10 != displayed_time / 10) {
                    status = stopwatch_draw_region(pixels, HUD_LEFT, HUD_TOP, HUD_RIGHT, HUD_BOTTOM);
                }
            } else {
                status = stopwatch_draw_frame(pixels);
            }
            if (status != ESP_OK) ESP_LOGW(TAG, "Display transfer: %s", esp_err_to_name(status));
            redraw_all = status != ESP_OK;
            displayed_screen = screen;
            displayed_phase = ball.phase;
            displayed_level = level;
            displayed_time = elapsed;
            next_frame = now + FRAME_PERIOD;
            dirty = false;
        }
        if (usb_ready) usb_input();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
