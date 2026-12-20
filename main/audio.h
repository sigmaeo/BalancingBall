#pragma once

#include "esp_err.h"

typedef enum { SOUND_PAGE, SOUND_WIN, SOUND_IMPACT, SOUND_POP } sound_t;
esp_err_t audio_init(void);
void audio_play(sound_t sound);
