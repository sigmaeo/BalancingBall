#pragma once

#include <stdbool.h>

enum {
    LEVEL_COUNT = 15, FIRST_BIRD_LEVEL = LEVEL_COUNT - 5, MAX_PATH_POINTS = 448,
    BIRD_ATTENTION_MIN = 1, BIRD_ATTENTION_MAX = 5, BIRD_HISTORY_SLOTS = 65,
};
#define BEAM_HEIGHT 29.0f
#define BALL_START 23.0f
#define GOAL_FROM_END 17.0f

typedef struct { float x, y; } point_t;
typedef struct { float x, y, z; } axis_t;
typedef enum { ENGLISH, GERMAN, LANGUAGE_COUNT } language_t;
typedef struct {
    int difficulty, bird_attention;
    language_t language;
} game_settings_t;
typedef struct {
    point_t center[MAX_PATH_POINTS], normal[MAX_PATH_POINTS];
    float distance[MAX_PATH_POINTS], lift[MAX_PATH_POINTS];
    unsigned short draw_points[MAX_PATH_POINTS];
    float half_width, ball_radius;
    int count, draw_count;
    bool bridges;
} course_t;
typedef enum { READY, RUNNING, FALLING, FELL, WON, POPPED } phase_t;
typedef struct {
    point_t position, velocity, contact_velocity;
    axis_t stripes;
    float height, vertical_speed, progress, lateral, radius;
    int segment;
    phase_t phase;
} ball_t;
typedef struct {
    float time, distance;
} movement_sample_t;
typedef struct {
    point_t position, heading, previous_ball;
    float time, still_time, dive, altitude, burst_time;
    float movement_time, travelled;
    movement_sample_t history[BIRD_HISTORY_SLOTS];
    int history_head, history_count, attention;
    bool hunting;
} bird_t;

float clampf(float value, float low, float high);
void course_create(course_t *course, int level);
float course_length(const course_t *course);
point_t course_point(const course_t *course, float distance, point_t *normal, float *lift);
void ball_reset(ball_t *ball, const course_t *course);
void ball_step(ball_t *ball, const course_t *course, axis_t gravity, int difficulty, float dt);
float beam_rise(int difficulty);
void bird_reset(bird_t *bird);
void bird_step(bird_t *bird, ball_t *ball, int attention, float dt);
