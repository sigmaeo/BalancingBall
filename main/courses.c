#include "game.h"

#include <math.h>
#include <string.h>

static const float pi = 3.14159265358979f;

static const point_t horseshoe[] = {
    {-137,-67}, {76,-67}, {133,-30}, {124,15}, {-100,17}, {-137,54}, {-102,100}, {122,100}
};
static const point_t corners[] = {
    {-129,-91}, {-68,-91}, {-68,-30}, {11,-30}, {11,32},
    {-95,32}, {-95,103}, {93,103}, {93,41}, {147,41}
};
static const point_t switchbacks[] = {
    {-113,-103}, {110,-103}, {137,-52}, {-108,-44}, {-148,2},
    {137,7}, {132,56}, {-133,67}, {-104,116}, {102,116}
};
static const point_t labyrinth[] = {
    {-98,-120}, {98,-121}, {141,-81}, {147,-38}, {99,-38}, {99,-76},
    {-56,-76}, {-56,-20}, {-145,-20}, {-145,41}, {-105,92}, {-32,132},
    {83,132}, {140,75}, {135,17}, {45,17}, {45,80}, {-32,80}, {-65,31}, {-13,10}
};
static const point_t double_bridge[] = {
    {-126,-115}, {61,-115}, {132,-71}, {119,-36}, {-124,-36}, {-146,7}, {-116,53},
    {125,53}, {135,96}, {90,126}, {11,125}, {11,-80}, {-75,-81}
};
static const point_t crossways[] = {
    {-110,-125}, {94,-125}, {142,-84}, {-112,-72}, {-143,-25}, {137,-20},
    {150,31}, {-132,35}, {-137,83}, {114,92}, {96,136}, {-39,136},
    {-71,106}, {26,-96}, {-46,-100}
};
static const point_t final_course[] = {
    {-122,-108}, {-25,-109}, {-25,-55}, {108,-55}, {132,-11}, {-127,-8}, {-140,46},
    {-102,85}, {125,85}, {112,128}, {48,132}, {20,105}, {34,-93}, {108,-101}
};

static point_t lerp(point_t a, point_t b, float t)
{
    return (point_t){a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
}

static float distance_between(point_t a, point_t b)
{
    return hypotf(b.x - a.x, b.y - a.y);
}

static void append(course_t *course, point_t point)
{
    if (course->count >= MAX_PATH_POINTS) return;
    const int i = course->count;
    const float step = i ? distance_between(point, course->center[i - 1]) : 0;
    if (i && step < .025f) return;
    course->center[i] = point;
    course->distance[i] = i ? course->distance[i - 1] + step : 0;
    ++course->count;
}

static void append_line(course_t *course, point_t end)
{
    const point_t start = course->center[course->count - 1];
    const int steps = (int)ceilf(distance_between(start, end) / 5.0f);
    for (int i = 1; i <= steps; ++i) append(course, lerp(start, end, (float)i / steps));
}

static void waypoint_course(course_t *course, const point_t *points, int count, float rounding)
{
    append(course, points[0]);
    for (int i = 1; i < count - 1; ++i) {
        const point_t previous = points[i - 1], corner = points[i], next = points[i + 1];
        const float incoming = distance_between(previous, corner), outgoing = distance_between(corner, next);
        const float reach = fminf(rounding, .48f * fminf(incoming, outgoing));
        const point_t start = lerp(corner, previous, reach / incoming);
        const point_t end = lerp(corner, next, reach / outgoing);
        append_line(course, start);
        const int steps = (int)ceilf(reach * .4f);
        for (int j = 1; j <= steps; ++j) {
            const float t = (float)j / steps;
            append(course, lerp(lerp(start, corner, t), lerp(corner, end, t), t));
        }
    }
    append_line(course, points[count - 1]);
}

static void angular_course(course_t *course, const point_t *points, int count)
{
    append(course, points[0]);
    for (int i = 1; i < count; ++i) append_line(course, points[i]);
}

#define WAYPOINTS(track, radius) waypoint_course(course, track, sizeof(track) / sizeof(*track), radius)

static void shape_course(course_t *course, int level)
{
    switch (level) {
    case 6: WAYPOINTS(horseshoe, 34); return;
    case 7: angular_course(course, corners, sizeof(corners) / sizeof(*corners)); return;
    case 9: WAYPOINTS(switchbacks, 24); return;
    case 10: WAYPOINTS(labyrinth, 22); return;
    case 12: WAYPOINTS(double_bridge, 24); return;
    case 13: WAYPOINTS(crossways, 23); return;
    case 14: WAYPOINTS(final_course, 21); return;
    default: break;
    }
    const int samples = level == 8 ? 211 : level == 11 ? 181 : 97;
    for (int i = 0; i < samples; ++i) {
        const float t = (float)i / (samples - 1);
        point_t p = {-153 + 306 * t, 14 - 28 * t};
        if (level == 1) p.y += 39 * sinf(pi * t) - 16;
        if (level == 2) p.y += 89 * sinf(pi * t) - 34;
        if (level == 3) p.y += 65 * sinf(2 * pi * t);
        if (level == 4) {
            const float angle = -pi / 2 + 0.285f + (2 * pi - 0.57f) * t;
            p = (point_t){107 * cosf(angle), 98 * sinf(angle) + 10};
        }
        if (level == 5) p.y = 63 * sinf(4 * pi * t - .8f) + 35 * (t - .5f);
        if (level == 8) {
            const float angle = -2.39f + 10.1f * t, radius = 153 - 110 * t;
            p = (point_t){radius * cosf(angle), 13 + radius * .90f * sinf(angle)};
        }
        if (level == 11) {
            const float angle = -.91f + (2 * pi - .36f) * t;
            p = (point_t){146 * sinf(angle), 13 + 99 * sinf(2 * angle)};
        }
        append(course, p);
    }
}

static float cross(point_t a, point_t b)
{
    return a.x * b.y - a.y * b.x;
}

typedef struct { float first, last; } bridge_span_t;

static void build_bridges(course_t *course)
{
    bridge_span_t spans[8];
    int count = 0;
    // Visit potential upper crossings in traversal order so a nearby pair can share a deck.
    for (int j = 2; j < course->count - 1; ++j) {
        const point_t b = course->center[j], next = course->center[j + 1];
        const point_t v = {next.x - b.x, next.y - b.y};
        for (int i = 0; i < j - 1; ++i) {
            if (course->distance[j] - course->distance[i + 1] < 60) break;
            const point_t a = course->center[i], end = course->center[i + 1];
            const point_t u = {end.x - a.x, end.y - a.y}, delta = {b.x - a.x, b.y - a.y};
            const float denominator = cross(u, v);
            if (fabsf(denominator) < .02f) continue;
            const float lower_t = cross(delta, v) / denominator, upper_t = cross(delta, u) / denominator;
            if (lower_t < 0 || lower_t >= 1 || upper_t < 0 || upper_t >= 1) continue;
            const float crossing = course->distance[j] + upper_t * (course->distance[j + 1] - course->distance[j]);
            if (count && crossing - 24 < spans[count - 1].last + 87) {
                spans[count - 1].last = fmaxf(spans[count - 1].last, crossing + 24);
            } else if (count < sizeof(spans) / sizeof(*spans)) {
                spans[count++] = (bridge_span_t){crossing - 24, crossing + 24};
            }
        }
    }
    for (int i = 0; i < course->count; ++i) {
        const float s = course->distance[i];
        for (int j = 0; j < count; ++j) {
            const float separation = fmaxf(spans[j].first - s, s - spans[j].last);
            const float t = clampf(1 - separation / 87.0f, 0, 1);
            course->lift[i] = fmaxf(course->lift[i], 34 * t * t * (3 - 2 * t));
        }
    }
    course->bridges = count > 0;
}

static bool fits_draw_segment(const course_t *course, int first, int end)
{
    const point_t a = course->center[first], b = course->center[end];
    const float span = course->distance[end] - course->distance[first];
    const bool raised = course->lift[first] > .01f || course->lift[first + 1] > .01f;
    for (int i = first + 1; i < end; ++i) {
        if ((course->lift[i] > .01f || course->lift[i + 1] > .01f) != raised) return false;
        const float t = (course->distance[i] - course->distance[first]) / span;
        const point_t p = lerp(a, b, t), q = course->center[i];
        const float lift = course->lift[first] + t * (course->lift[end] - course->lift[first]);
        if (fabsf(p.x - q.x) + fabsf(p.y - q.y) > .36f || fabsf(lift - course->lift[i]) > .30f) return false;
    }
    return true;
}

static void simplify_for_drawing(course_t *course)
{
    int first = 0;
    course->draw_points[course->draw_count++] = first;
    while (first < course->count - 1) {
        int next = first + 1;
        while (next < course->count - 1 && course->distance[next + 1] - course->distance[first] < 19 &&
               fits_draw_segment(course, first, next + 1)) ++next;
        course->draw_points[course->draw_count++] = next;
        first = next;
    }
}

void course_create(course_t *course, int level)
{
    static const float widths[LEVEL_COUNT] = {17,17,17,17,17,16,15,14,13.4f,12.8f,12.2f,11.8f,11.1f,10.4f,10};
    memset(course, 0, sizeof(*course));
    course->half_width = widths[level];
    course->ball_radius = fminf(12, course->half_width - .7f);
    shape_course(course, level);
    for (int i = 0; i < course->count; ++i) {
        const point_t a = course->center[i > 0 ? i - 1 : i];
        const point_t b = course->center[i < course->count - 1 ? i + 1 : i];
        const float length = distance_between(a, b);
        course->normal[i] = (point_t){(a.y - b.y) / length, (b.x - a.x) / length};
    }
    if (level >= 11) build_bridges(course);
    simplify_for_drawing(course);
}

float course_length(const course_t *course)
{
    return course->distance[course->count - 1];
}

point_t course_point(const course_t *course, float distance, point_t *normal, float *lift)
{
    distance = clampf(distance, 0, course_length(course));
    int i = 0, end = course->count - 1;
    while (end - i > 1) {
        const int mid = (i + end) / 2;
        if (course->distance[mid] > distance) end = mid;
        else i = mid;
    }
    const float t = (distance - course->distance[i]) / (course->distance[i + 1] - course->distance[i]);
    if (normal) *normal = course->normal[i];
    if (lift) *lift = course->lift[i] + t * (course->lift[i + 1] - course->lift[i]);
    return lerp(course->center[i], course->center[i + 1], t);
}
