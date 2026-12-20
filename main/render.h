#pragma once

#include "game.h"
#include "records.h"
#include <stdint.h>

typedef enum { SPLASH, PLAYFIELD, SCORES, SETTINGS } screen_t;
enum {
    SLIDER_LEFT = 105, SLIDER_RIGHT = 361, DIFFICULTY_Y = 229, ATTENTION_Y = 318,
    LANGUAGE_LEFT = 112, LANGUAGE_RIGHT = 354, LANGUAGE_Y = 137,
    HUD_LEFT = 126, HUD_TOP = 19, HUD_RIGHT = 340, HUD_BOTTOM = 92,
};

void render_prepare(uint16_t *landscape, const course_t *course, int level);
void render_frame(uint16_t *pixels, const uint16_t *landscape, screen_t screen, const course_t *course,
                  const ball_t *ball, const bird_t *bird, axis_t tilt, int level, uint32_t elapsed, int difficulty,
                  int rank, bool motion_ready, const game_settings_t *settings, const char *version);
