#include "game.h"

#include <math.h>
#include <stddef.h>

static const float gravity_scale = 9.81f * 110.0f; // 110 world pixels per metre

float clampf(float value, float low, float high)
{
    return fminf(high, fmaxf(low, value));
}

static point_t measure_contact(ball_t *ball, const course_t *course)
{
    // Measure against adjacent track only, including when a bridge is directly overhead.
    const float reach = 25.0f;
    int first = ball->segment, last = first;
    while (first > 0 && course->distance[first] > ball->progress - reach) --first;
    while (last < course->count - 2 && course->distance[last + 1] < ball->progress + reach) ++last;
    float smallest_distance = INFINITY;
    point_t normal = {0, 1};
    for (int i = first; i <= last; ++i) {
        const point_t a = course->center[i], b = course->center[i + 1];
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float length = course->distance[i + 1] - course->distance[i];
        const float x = ball->position.x - a.x, y = ball->position.y - a.y;
        float along = (x * dx + y * dy) / length;
        if (i > 0) along = fmaxf(0, along);
        if (i < course->count - 2) along = fminf(length, along);
        const float ex = x - dx * along / length, ey = y - dy * along / length;
        const float squared = ex * ex + ey * ey;
        if (squared < smallest_distance) {
            smallest_distance = squared;
            normal = (point_t){-dy / length, dx / length};
            ball->segment = i;
            ball->progress = course->distance[i] + along;
            ball->lateral = ex * normal.x + ey * normal.y;
        }
    }
    return normal;
}

void ball_reset(ball_t *ball, const course_t *course)
{
    float lift;
    const point_t start = course_point(course, BALL_START, NULL, &lift);
    *ball = (ball_t){
        .position = start,
        .height = BEAM_HEIGHT + course->ball_radius + lift,
        .stripes = {0.64f, -0.58f, 0.504f},
        .progress = BALL_START,
        .radius = course->ball_radius,
        .phase = READY,
    };
    while (course->distance[ball->segment + 1] < BALL_START) ++ball->segment;
    measure_contact(ball, course);
}

float beam_rise(int difficulty)
{
    return 1.65f - clampf(difficulty, 0, 100) * 0.015f;
}

static void roll_stripes(ball_t *ball, float dx, float dy)
{
    const float distance = hypotf(dx, dy);
    if (distance < 0.001f) return;
    const float x = -dy / distance, y = dx / distance;
    const float angle = distance / ball->radius;
    const float c = cosf(angle), s = sinf(angle);
    const axis_t p = ball->stripes;
    const float dot = (x * p.x + y * p.y) * (1 - c);
    ball->stripes = (axis_t){p.x * c + y * p.z * s + x * dot,
                            p.y * c - x * p.z * s + y * dot,
                            p.z * c + (x * p.y - y * p.x) * s};
}

void ball_step(ball_t *ball, const course_t *course, axis_t gravity, int difficulty, float dt)
{
    if (ball->phase == FALLING) {
        ball->position.x += ball->velocity.x * dt;
        ball->position.y += ball->velocity.y * dt;
        ball->vertical_speed -= gravity_scale * dt;
        ball->height += ball->vertical_speed * dt;
        roll_stripes(ball, ball->contact_velocity.x * dt, ball->contact_velocity.y * dt);
        if (ball->height <= ball->radius) {
            ball->height = ball->radius;
            ball->phase = FELL;
        }
        return;
    }
    if (ball->phase != RUNNING) return;

    // A solid sphere rolling without slip accelerates at 5/7 of planar gravity.
    // The shallow quadratic cross-section raises the height by rise at either edge.
    const point_t n = measure_contact(ball, course);
    const float rise = beam_rise(difficulty);
    const float slope = 2 * rise * ball->lateral / (course->half_width * course->half_width);
    const int i = ball->segment;
    const float ramp = (course->lift[i + 1] - course->lift[i]) / (course->distance[i + 1] - course->distance[i]);
    const point_t gradient = {slope * n.x + ramp * n.y, slope * n.y - ramp * n.x};
    const float normal_force = (gravity.z + gravity.x * gradient.x + gravity.y * gradient.y) /
                               (1 + gradient.x * gradient.x + gradient.y * gradient.y);
    const float speed = hypotf(ball->velocity.x, ball->velocity.y);
    const float drag = 0.90f + 6.0f / fmaxf(6, speed);
    const float rolling_gravity = gravity_scale * (5.0f / 7.0f);
    ball->velocity.x += (rolling_gravity * (gravity.x - normal_force * gradient.x) - ball->velocity.x * drag) * dt;
    ball->velocity.y += (rolling_gravity * (gravity.y - normal_force * gradient.y) - ball->velocity.y * drag) * dt;
    const float dx = ball->velocity.x * dt, dy = ball->velocity.y * dt;
    ball->position.x += dx;
    ball->position.y += dy;
    roll_stripes(ball, dx, dy);
    const point_t contact = measure_contact(ball, course);
    const int j = ball->segment;
    const float fraction = clampf((ball->progress - course->distance[j]) /
                                  (course->distance[j + 1] - course->distance[j]), 0, 1);
    const float lift = course->lift[j] + fraction * (course->lift[j + 1] - course->lift[j]);
    const float side = ball->lateral / course->half_width;
    ball->height = BEAM_HEIGHT + lift + ball->radius + rise * (side * side - 1);

    const float length = course_length(course);
    if (fabsf(side) > 1 || ball->progress < 0 || ball->progress > length) {
        ball->contact_velocity = ball->velocity;
        ball->vertical_speed = ramp * (ball->velocity.x * contact.y - ball->velocity.y * contact.x);
        ball->phase = FALLING;
    } else if (ball->progress >= length - GOAL_FROM_END && fabsf(side) < 0.83f) {
        ball->phase = WON;
    }
}

void bird_reset(bird_t *bird)
{
    *bird = (bird_t){.position = {-115, -54}, .heading = {1, 0}, .altitude = 91};
}

static float recent_travel(const bird_t *bird, float seconds)
{
    const float cutoff = bird->movement_time - seconds;
    movement_sample_t after = {bird->movement_time, bird->travelled};
    int index = bird->history_head;
    for (int i = 0; i < bird->history_count; ++i) {
        const movement_sample_t before = bird->history[index];
        if (before.time <= cutoff) {
            const float t = (cutoff - before.time) / (after.time - before.time);
            return bird->travelled - (before.distance + t * (after.distance - before.distance));
        }
        after = before;
        if (--index < 0) index = BIRD_HISTORY_SLOTS - 1;
    }
    return INFINITY; // Wait for a complete observation window before approaching.
}

static void observe_ball(bird_t *bird, const ball_t *ball, int attention, float dt)
{
    if (ball->phase != RUNNING) {
        bird->hunting = false;
        bird->still_time = 0;
        bird->dive = 0;
        return;
    }
    if (attention != bird->attention) {
        bird->attention = attention;
        bird->hunting = false;
        bird->still_time = 0;
        bird->dive = 0;
    }
    if (!bird->history_count) {
        bird->history_count = 1;
        bird->previous_ball = ball->position;
    }
    const float moved = hypotf(ball->position.x - bird->previous_ball.x, ball->position.y - bird->previous_ball.y);
    bird->previous_ball = ball->position;
    bird->movement_time += dt;
    bird->travelled += moved;
    // Sample at about 30 Hz and interpolate at the edge of each one- or two-second window.
    if (bird->movement_time - bird->history[bird->history_head].time >= .033f) {
        bird->history_head = (bird->history_head + 1) % BIRD_HISTORY_SLOTS;
        bird->history[bird->history_head] = (movement_sample_t){bird->movement_time, bird->travelled};
        if (bird->history_count < BIRD_HISTORY_SLOTS) ++bird->history_count;
    }

    if (attention == BIRD_ATTENTION_MIN) {
        if (hypotf(ball->velocity.x, ball->velocity.y) < 1 && moved < 1.2f * dt) {
            bird->still_time += dt;
        } else {
            bird->still_time = 0;
        }
        bird->hunting = bird->still_time >= 1.15f;
    } else if (attention == 2) {
        bird->hunting = recent_travel(bird, bird->hunting ? 1 : 2) < ball->radius;
    } else {
        bird->hunting = recent_travel(bird, 1) < 2 * ball->radius * (attention - 2);
    }
}

void bird_step(bird_t *bird, ball_t *ball, int attention, float dt)
{
    bird->time += dt;
    if (ball->phase == POPPED) bird->burst_time += dt;
    observe_ball(bird, ball, attention, dt);
    point_t target = ball->position;
    float speed = 49 + 8 * (attention - BIRD_ATTENTION_MIN);
    if (!bird->hunting) {
        const float angle = bird->time * .62f + 3.5f;
        target = (point_t){126 * cosf(angle) + 19 * cosf(angle * 2.2f),
                           94 * sinf(angle) + 14 * sinf(angle * 2.5f)};
        speed = 96;
    }
    const float dx = target.x - bird->position.x, dy = target.y - bird->position.y;
    const float distance = hypotf(dx, dy);
    if (distance > 1) {
        const float step = fminf(speed * dt, bird->hunting ? fmaxf(0, distance - 11) : distance);
        const float turn = fminf(1, 8 * dt);
        bird->position.x += step * dx / distance;
        bird->position.y += step * dy / distance;
        bird->heading.x += turn * (dx / distance - bird->heading.x);
        bird->heading.y += turn * (dy / distance - bird->heading.y);
    }

    if (bird->hunting && distance < 17) {
        bird->dive = fminf(1, bird->dive + dt / .43f);
    } else {
        bird->dive = 0;
    }
    if (bird->dive >= 1) {
        ball->phase = POPPED;
        bird->burst_time = 0;
        bird->hunting = false;
    }
    const float neutral_height = 91 + 6 * sinf(bird->time * 1.7f);
    const float attack_height = fminf(neutral_height, ball->height + 5);
    const float height = neutral_height + (attack_height - neutral_height) * bird->dive;
    bird->altitude += fminf(1, (bird->dive > 0 ? 21 : 5) * dt) * (height - bird->altitude);
}
