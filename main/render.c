#include "render.h"
#include "stopwatch_board.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

extern const uint8_t meadow_start[] asm("_binary_meadow_rgb_start");
extern const uint8_t splash_start[] asm("_binary_splash_rgb_start");
extern const uint8_t font_start[] asm("_binary_font_bin_start");

typedef uint16_t color_t;
typedef struct { float sx, cx, sy, cy; } camera_t;
typedef enum { SMALL, MEDIUM, LARGE } font_t;
static uint16_t *frame;
enum { GLYPH_COUNT = 102, CENTER_X = 233, CENTER_Y = 233 };

static const char *const level_names[LANGUAGE_COUNT][LEVEL_COUNT] = {
    [ENGLISH] = {
        "Daisies", "Gentle Arc", "Flower Bend", "S-Curve", "Meadow Ring",
        "Double Wave", "Horseshoe", "Right Angles", "Meadow Spiral", "Switchbacks",
        "Meadow Maze", "Figure-Eight Bridge", "Double Bridge", "Crossways", "Bird Finale"
    },
    [GERMAN] = {
        "Gänseblümchen", "Sanfter Bogen", "Blütenkurve", "S-Kurve", "Wiesenring",
        "Doppelwelle", "Hufeisen", "Knickweg", "Wiesenspirale", "Serpentinen",
        "Wiesenlabyrinth", "Achterbrücke", "Doppelbrücke", "Kreuz und quer", "Vogelfinale"
    },
};

typedef struct {
    const char *splash, *scores, *setup, *language, *difficulty, *attention;
    const char *easy, *hard, *setup_exit, *scores_exit, *empty, *entry_hint, *no_date;
    const char *start, *motion_missing, *fall, *peck, *finish, *rank, *unsaved, *swipe, *keep_moving;
} ui_text_t;

static const ui_text_t ui_text[LANGUAGE_COUNT] = {
    [ENGLISH] = {
        .splash = "Tap, Blue or Yellow", .scores = "High Scores", .setup = "Settings",
        .language = "Language", .difficulty = "Beam difficulty", .attention = "Bird attention",
        .easy = "Easy", .hard = "Hard", .setup_exit = "Yellow or Blue to exit",
        .scores_exit = "Yellow Setup   Blue back", .empty = "No times yet",
        .entry_hint = "Reach the target to record a time.", .no_date = "No date",
        .start = "Blue to start", .motion_missing = "Motion sensor unavailable",
        .fall = "Off the beam! Blue to retry", .peck = "Popped! Blue to retry",
        .finish = "Target reached!", .rank = "Target reached! Place %d", .unsaved = "Target reached! Save failed",
        .swipe = "Swipe for levels", .keep_moving = "Keep the ball moving",
    },
    [GERMAN] = {
        .splash = "Antippen, Blau oder Gelb", .scores = "Bestenliste", .setup = "Einstellungen",
        .language = "Sprache", .difficulty = "Schwierigkeit", .attention = "Vogel-Aufmerksamkeit",
        .easy = "Leicht", .hard = "Schwer", .setup_exit = "Gelb oder Blau zurück",
        .scores_exit = "Gelb Setup   Blau zurück", .empty = "Noch keine Zeiten",
        .entry_hint = "Erreiche das Ziel, um dich einzutragen.", .no_date = "Ohne Datum",
        .start = "Blau zum Start", .motion_missing = "Neigungssensor fehlt",
        .fall = "Daneben! Blau für Neustart", .peck = "Gepikst! Blau für Neustart",
        .finish = "Ziel erreicht!", .rank = "Ziel erreicht! Platz %d", .unsaved = "Ziel erreicht! Nur im Speicher",
        .swipe = "Wischen für Level", .keep_moving = "In Bewegung bleiben",
    },
};

static color_t rgb(int r, int g, int b)
{
    const unsigned native = ((r & 248) << 8) | ((g & 252) << 3) | (b >> 3);
    return __builtin_bswap16(native);
}

static color_t mix(color_t dst, color_t src, unsigned alpha)
{
    if (alpha >= 32) return src;
    const unsigned a = __builtin_bswap16(dst), b = __builtin_bswap16(src);
    const unsigned rb = (a & 0xf81f) * (32 - alpha) + (b & 0xf81f) * alpha;
    const unsigned g = (a & 0x07e0) * (32 - alpha) + (b & 0x07e0) * alpha;
    return __builtin_bswap16(((rb >> 5) & 0xf81f) | ((g >> 5) & 0x07e0));
}

static void pixel(int x, int y, color_t color, unsigned alpha)
{
    if ((unsigned)x >= SCREEN_SIZE || (unsigned)y >= SCREEN_SIZE) return;
    uint16_t *p = frame + y * SCREEN_SIZE + x;
    *p = mix(*p, color, alpha);
}

static void span(int x0, int x1, int y, color_t color, unsigned alpha)
{
    if ((unsigned)y >= SCREEN_SIZE || x0 > x1) return;
    if (x0 < 0) x0 = 0;
    if (x1 >= SCREEN_SIZE) x1 = SCREEN_SIZE - 1;
    uint16_t *row = frame + y * SCREEN_SIZE;
    if (alpha == 32) {
        for (int x = x0; x <= x1; ++x) row[x] = color;
    } else {
        for (int x = x0; x <= x1; ++x) row[x] = mix(row[x], color, alpha);
    }
}

static void disk(int x, int y, int rx, int ry, color_t color, unsigned alpha)
{
    for (int j = -ry; j <= ry; ++j) {
        const float h = (float)j / ry;
        const int half = (int)(rx * sqrtf(1 - h * h) + 0.25f);
        span(x - half, x + half, y + j, color, alpha);
    }
}

static void rounded(int left, int top, int right, int bottom, int radius, color_t color, unsigned alpha)
{
    for (int y = top; y <= bottom; ++y) {
        const int nearest = y < top + radius ? top + radius - y : y > bottom - radius ? y - bottom + radius : 0;
        const int inset = radius - (int)sqrtf(radius * radius - nearest * nearest);
        span(left + inset, right - inset, y, color, alpha);
    }
}

static void line(point_t a, point_t b, color_t color)
{
    int x = lroundf(a.x), y = lroundf(a.y), x1 = lroundf(b.x), y1 = lroundf(b.y);
    const int dx = x < x1 ? x1 - x : x - x1, sx = x < x1 ? 1 : -1;
    const int dy = y < y1 ? y - y1 : y1 - y, sy = y < y1 ? 1 : -1;
    int error = dx + dy;
    while (true) {
        pixel(x, y, color, 32);
        if (x == x1 && y == y1) break;
        const int doubled = 2 * error;
        if (doubled >= dy) { error += dy; x += sx; }
        if (doubled <= dx) { error += dx; y += sy; }
    }
}

static void polygon(const point_t p[], int count, color_t color, unsigned alpha, bool grain)
{
    float minimum = p[0].y, maximum = p[0].y;
    for (int i = 1; i < count; ++i) {
        minimum = fminf(minimum, p[i].y);
        maximum = fmaxf(maximum, p[i].y);
    }
    for (int y = (int)ceilf(minimum - .5f); y < maximum - .5f; ++y) {
        const float center = y + .5f;
        float left = INFINITY, right = -INFINITY;
        for (int i = 0, j = count - 1; i < count; j = i++) {
            const point_t a = p[j], b = p[i];
            if ((a.y > center) == (b.y > center)) continue;
            const float edge = a.x + (center - a.y) * (b.x - a.x) / (b.y - a.y);
            left = fminf(left, edge);
            right = fmaxf(right, edge);
        }
        if (right < left) continue;
        const int x0 = (int)ceilf(left - .5f), x1 = (int)ceilf(right - .5f) - 1;
        span(x0, x1, y, color, alpha);
        if (grain) {
            const color_t grain_color = (y & 2) ? rgb(238, 181, 120) : rgb(45, 23, 18);
            for (int x = x0 + (y * 17 & 3); x <= x1; x += 4) {
                pixel(x, y, grain_color, 3 + ((x * 53u ^ y * 119u) & 3));
            }
        }
    }
}

static point_t projected(camera_t c, point_t p, float z)
{
    const float yz = p.y * c.sx + z * c.cx;
    return (point_t){CENTER_X + p.x * c.cy + yz * c.sy,
                     CENTER_Y + p.y * c.cx - z * c.sx};
}

static point_t offset(point_t p, point_t n, float amount)
{
    return (point_t){p.x + n.x * amount, p.y + n.y * amount};
}

static int glyph_id(const unsigned char **p)
{
    const unsigned char a = *(*p)++;
    if (a == 0xc3 && **p) {
        const unsigned char b = *(*p)++;
        const unsigned char german[] = {0xa4, 0xb6, 0xbc, 0x84, 0x96, 0x9c, 0x9f};
        for (int i = 0; i < 7; ++i) if (b == german[i]) return 95 + i;
    }
    return a >= 32 && a < 127 ? a - 32 : '?' - 32;
}

static const uint8_t *glyph(font_t font, const unsigned char **p)
{
    return font_start + (GLYPH_COUNT * font + glyph_id(p)) * 8;
}

static void text_at(int x, int y, const char *text, font_t font, color_t color, bool centered)
{
    const unsigned char *p = (const unsigned char *)text;
    if (centered) {
        int width = 0;
        while (*p) width += glyph(font, &p)[7];
        x -= width / 2;
        p = (const unsigned char *)text;
    }
    while (*p) {
        const uint8_t *g = glyph(font, &p);
        const uint32_t index = g[0] | g[1] << 8 | g[2] << 16 | (uint32_t)g[3] << 24;
        const uint8_t *mask = font_start + 3 * GLYPH_COUNT * 8 + index;
        for (int j = 0; j < g[5]; ++j) {
            for (int i = 0; i < g[4]; ++i) {
                const unsigned alpha = (mask[j * g[4] + i] + 4) >> 3;
                if (alpha) pixel(x + i, y + j + g[6], color, alpha);
            }
        }
        x += g[7];
    }
}

static unsigned random_next(unsigned *state)
{
    *state = 1664525u * *state + 1013904223u;
    return *state >> 16;
}

void render_prepare(uint16_t *landscape, const course_t *course, int level)
{
    frame = landscape;
    memcpy(frame, meadow_start, SCREEN_SIZE * SCREEN_SIZE * sizeof(*frame));
    const int palettes[LEVEL_COUNT][6] = {
        {251, 247, 215, 255, 195, 59}, {255, 166, 168, 251, 211, 121},
        {247, 214, 75, 181, 91, 39}, {198, 171, 248, 251, 218, 112},
        {136, 205, 248, 250, 208, 83}, {239, 118, 157, 250, 219, 108},
        {184, 219, 250, 233, 152, 72}, {252, 171, 87, 255, 228, 129},
        {248, 225, 233, 230, 120, 157}, {171, 168, 242, 255, 224, 142},
        {246, 198, 118, 171, 96, 42}, {197, 232, 247, 122, 160, 247},
        {251, 146, 127, 248, 230, 179}, {224, 165, 221, 252, 214, 128},
        {255, 238, 199, 222, 125, 62}
    };
    const int *p = palettes[level];
    unsigned random = 591 + 113 * level;
    for (int group = 0; group < 30; ++group) {
        const int cx = 53 + random_next(&random) % 360, cy = 59 + random_next(&random) % 344;
        const int count = 2 + random_next(&random) % 4;
        for (int i = 0; i < count; ++i) {
            const int x = cx + (int)(random_next(&random) % 37) - 18;
            const int y = cy + (int)(random_next(&random) % 31) - 15;
            if ((x - 233) * (x - 233) + (y - 233) * (y - 233) > 204 * 204) continue;
            bool near_beam = false;
            for (int j = 0; j < course->count; j += 3) {
                const float dx = x - CENTER_X - course->center[j].x;
                const float dy = y - CENTER_Y - course->center[j].y;
                const float clearing = course->half_width + 11;
                if (dx * dx + dy * dy < clearing * clearing) { near_beam = true; break; }
            }
            if (near_beam) continue;
            const int size = 2 + random_next(&random) % 3;
            const float shift = (random_next(&random) % 63) * .1f;
            const int petals = level == 0 ? 7 : level == 3 ? 5 : 6;
            disk(x + 1, y + 2, size + 2, size, rgb(15, 47, 30), 19);
            disk(x - 2, y + size, 3, 1, rgb(118, 163, 63), 28);
            for (int k = 0; k < petals; ++k) {
                const float angle = shift + k * (6.2831853f / petals);
                disk(x + lroundf(size * cosf(angle)), y + lroundf(size * sinf(angle)),
                     size > 2 ? 2 : 1, size > 3 ? 2 : 1, rgb(p[0], p[1], p[2]), 28 + (k & 3));
            }
            disk(x, y, size > 3 ? 2 : 1, size > 3 ? 2 : 1, rgb(p[3], p[4], p[5]), 32);
        }
    }
}

static void beam_shadow(const course_t *course)
{
    const float w = course->half_width + 3;
    for (int j = 0; j < course->draw_count - 1; ++j) {
        const int i = course->draw_points[j], next = course->draw_points[j + 1];
        const point_t a = offset(course->center[i], (point_t){CENTER_X + 7, CENTER_Y + 12}, 1 + course->lift[i] * .18f);
        const point_t b = offset(course->center[next], (point_t){CENTER_X + 7, CENTER_Y + 12}, 1 + course->lift[next] * .18f);
        const point_t n = course->normal[i], m = course->normal[next];
        const point_t p[] = {offset(a, n, -w), offset(b, m, -w), offset(b, m, w), offset(a, n, w)};
        polygon(p, 4, rgb(12, 39, 20), 13, false);
    }
}

static void beam_legs(camera_t camera, const course_t *course)
{
    const float length = course_length(course);
    const int supports = length > 650 ? (int)(length / 124) : length > 480 ? 4 : 2;
    for (int i = 0; i < supports; ++i) {
        const float distance = 55 + i * (length - 110) / (supports - 1);
        point_t normal;
        float lift;
        const point_t p = course_point(course, distance, &normal, &lift);
        const point_t tangent = {normal.y, -normal.x};
        for (int side = -1; side <= 1; side += 2) {
            const point_t foot = offset(p, normal, (course->half_width + 8 + .17f * lift) * side);
            const point_t shoulder = offset(p, normal, course->half_width * .47f * side);
            const point_t a = projected(camera, offset(shoulder, tangent, -7), BEAM_HEIGHT + lift - 8);
            const point_t b = projected(camera, offset(shoulder, tangent, 7), BEAM_HEIGHT + lift - 8);
            const point_t c = projected(camera, offset(foot, tangent, 7), 3);
            const point_t d = projected(camera, offset(foot, tangent, -7), 3);
            const point_t floor = projected(camera, foot, 0);
            disk(floor.x + 3, floor.y + 2, 10, 5, rgb(20, 45, 22), 17);
            polygon((point_t[]){a, b, c, d}, 4,
                    side > 0 ? rgb(216, 174, 113) : rgb(239, 204, 148), 32, true);
            polygon((point_t[]){d, c, projected(camera, offset(foot, tangent, 7), 0),
                                projected(camera, offset(foot, tangent, -7), 0)},
                    4, rgb(167, 127, 79), 32, false);
            line(a, d, rgb(246, 216, 164));
        }
    }
}

static point_t deck(camera_t c, const course_t *course, int i, float side, float z)
{
    return projected(c, offset(course->center[i], course->normal[i], side), z + course->lift[i]);
}

static bool elevated(const course_t *course, int segment)
{
    return course->lift[segment] > .01f || course->lift[segment + 1] > .01f;
}

static void beam_deck(camera_t camera, const course_t *course, int difficulty, bool raised)
{
    const float w = course->half_width;
    const float rise = beam_rise(difficulty);
    const int across = w > 15 ? 6 : 4;
    for (int j = 0; j < course->draw_count - 1; ++j) {
        const int i = course->draw_points[j], next = course->draw_points[j + 1];
        if (elevated(course, i) != raised) continue;
        for (int side = -1; side <= 1; side += 2) {
            const float edge = side * w;
            const point_t p[] = {deck(camera, course, i, edge, BEAM_HEIGHT),
                                 deck(camera, course, next, edge, BEAM_HEIGHT),
                                 deck(camera, course, next, edge, BEAM_HEIGHT - 9),
                                 deck(camera, course, i, edge, BEAM_HEIGHT - 9)};
            polygon(p, 4, side > 0 ? rgb(96, 48, 28) : rgb(114, 58, 33), 32, true);
        }
    }
    for (int i = 0; i < course->count; i += course->count - 1) {
        if ((course->lift[i] > .01f) != raised) continue;
        const point_t cap[] = {deck(camera, course, i, -w, BEAM_HEIGHT), deck(camera, course, i, w, BEAM_HEIGHT),
                               deck(camera, course, i, w, BEAM_HEIGHT - 9), deck(camera, course, i, -w, BEAM_HEIGHT - 9)};
        polygon(cap, 4, rgb(108, 57, 32), 32, true);
    }
    for (int j = 0; j < course->draw_count - 1; ++j) {
        const int i = course->draw_points[j], next = course->draw_points[j + 1];
        if (elevated(course, i) != raised) continue;
        const int height_light = 13 * fminf(course->lift[i], course->lift[next]) / 34;
        for (int strip = 0; strip < across; ++strip) {
            const float a = 2.0f * strip / across - 1, b = 2.0f * (strip + 1) / across - 1;
            const float ha = BEAM_HEIGHT + rise * (a * a - 1), hb = BEAM_HEIGHT + rise * (b * b - 1);
            const point_t p[] = {deck(camera, course, i, a * w, ha), deck(camera, course, next, a * w, ha),
                                 deck(camera, course, next, b * w, hb), deck(camera, course, i, b * w, hb)};
            const int light = 14 - 24 * strip / across + ((i * 13 + strip * 7) % 5) + height_light;
            polygon(p, 4, rgb(143 + light, 77 + light, 41 + light / 2), 32, true);
        }
        for (int side = -1; side <= 1; side += 2) {
            const float edge = side * (w - 2.6f);
            line(deck(camera, course, i, side * w, BEAM_HEIGHT),
                 deck(camera, course, next, side * w, BEAM_HEIGHT),
                 height_light > 6 ? rgb(213, 147, 84) : side < 0 ? rgb(197, 126, 74) : rgb(121, 61, 35));
            const float start = course->distance[i], end = course->distance[next];
            const point_t a = deck(camera, course, i, edge, BEAM_HEIGHT);
            const point_t b = deck(camera, course, next, edge, BEAM_HEIGHT);
            for (float stitch = 7 * floorf(start / 7); stitch < end; stitch += 7) {
                if (stitch + 2.8f <= start) continue;
                const float f = fmaxf(0, (stitch - start) / (end - start));
                const float g = fminf(1, (stitch + 2.8f - start) / (end - start));
                const point_t p = {a.x + f * (b.x - a.x), a.y + f * (b.y - a.y)};
                const point_t q = {a.x + g * (b.x - a.x), a.y + g * (b.y - a.y)};
                line(p, q, rgb(204, 144, 91));
            }
        }
    }
    point_t normal;
    float lift;
    const point_t target = course_point(course, course_length(course) - GOAL_FROM_END, &normal, &lift);
    if ((lift > .01f) != raised) return;
    const point_t tangent = {normal.y, -normal.x};
    const float z = BEAM_HEIGHT + lift - rise + .25f;
    const float mark = fminf(8.7f, w - 3);
    const color_t burnt = rgb(62, 29, 19), scorched = rgb(105, 50, 25);
    for (int i = 0; i < 28; ++i) {
        const float a = i * (6.2831853f / 28), b = (i + 1) * (6.2831853f / 28);
        const point_t p = offset(offset(target, normal, mark * sinf(a)), tangent, mark * cosf(a));
        const point_t q = offset(offset(target, normal, mark * sinf(b)), tangent, mark * cosf(b));
        line(projected(camera, p, z), projected(camera, q, z), scorched);
    }
    const point_t dirs[] = {normal, tangent};
    for (int i = 0; i < 2; ++i) {
        for (int j = -1; j <= 1; ++j) {
            const point_t p = offset(target, dirs[1 - i], j);
            line(projected(camera, offset(p, dirs[i], -mark - 2), z), projected(camera, offset(p, dirs[i], mark + 2), z),
                 j ? scorched : burnt);
        }
    }
}

static void paint_ball(camera_t camera, const ball_t *ball)
{
    const point_t center = projected(camera, ball->position, ball->height);
    const point_t v = projected(camera, (point_t){ball->stripes.x, ball->stripes.y}, ball->stripes.z);
    const float ax = v.x - CENTER_X, ay = v.y - CENTER_Y;
    const float az = camera.cy * (camera.sx * ball->stripes.y + camera.cx * ball->stripes.z) -
                     camera.sy * ball->stripes.x;
    const int palette[][3] = {{251, 95, 78}, {255, 196, 60}, {56, 187, 163},
                              {83, 150, 236}, {250, 237, 191}, {245, 112, 99}};
    const int bound = ceilf(ball->radius);
    for (int y = (int)center.y - bound; y <= center.y + bound; ++y) {
        for (int x = (int)center.x - bound; x <= center.x + bound; ++x) {
            const float dx = (x + .5f - center.x) / ball->radius, dy = (y + .5f - center.y) / ball->radius;
            const float square = dx * dx + dy * dy;
            if (square >= 1.03f) continue;
            const float z = sqrtf(fmaxf(0, 1 - square));
            const float belt = clampf((dx * ax + dy * ay + z * az + 1) * 2.999f, 0, 5.999f);
            const int *base = palette[(int)belt];
            const float diffuse = .45f + .56f * fmaxf(0, -.38f * dx - .54f * dy + .75f * z);
            const float s = fmaxf(0, -.24f * dx - .37f * dy + .895f * z);
            const float s4 = s * s * s * s;
            const float gleam = 108 * s4 * s4 * s4 * s4;
            const color_t color = rgb(clampf(base[0] * diffuse + gleam, 0, 255),
                                      clampf(base[1] * diffuse + gleam, 0, 255),
                                      clampf(base[2] * diffuse + gleam, 0, 255));
            pixel(x, y, color, clampf(16 + (1 - square) * 200, 0, 32));
        }
    }
}

static point_t bird_vertex(camera_t camera, const bird_t *bird, point_t heading, float forward, float side, float z)
{
    const point_t normal = {-heading.y, heading.x};
    return projected(camera, offset(offset(bird->position, heading, forward), normal, side), bird->altitude + z);
}

static void paint_bird(camera_t camera, const bird_t *bird, const ball_t *ball)
{
    const float length = fmaxf(.1f, hypotf(bird->heading.x, bird->heading.y));
    const point_t heading = {bird->heading.x / length, bird->heading.y / length};
    const point_t shade = projected(camera, bird->position, 0);
    disk(shade.x + 8, shade.y + 13, 14, 8, rgb(15, 44, 27), 10);
    const float flap = sinf(bird->time * 27);
    const color_t dark = rgb(81, 57, 48), ochre = rgb(171, 120, 71), cream = rgb(249, 214, 157);
    const point_t tail[] = {
        bird_vertex(camera, bird, heading, -6,-3,0), bird_vertex(camera, bird, heading, -20,-6,0),
        bird_vertex(camera, bird, heading, -17,0,0), bird_vertex(camera, bird, heading, -20,6,0),
        bird_vertex(camera, bird, heading, -6,3,0),
    };
    polygon(tail, 5, dark, 32, false);
    for (int side = -1; side <= 1; side += 2) {
        const float span = side * (19 + 6 * flap - 6 * bird->dive);
        const point_t wing[] = {
            bird_vertex(camera, bird, heading, 6, 2 * side, 0),
            bird_vertex(camera, bird, heading, -1, .61f * span, 3 * flap),
            bird_vertex(camera, bird, heading, -12, span, 9 * flap),
            bird_vertex(camera, bird, heading, -15, .78f * span, 4 * flap),
            bird_vertex(camera, bird, heading, -10, 4 * side, 0),
        };
        polygon(wing, 5, dark, 32, false);
        const point_t feather[] = {
            wing[0], wing[1], bird_vertex(camera, bird, heading, -9, .76f * span, 6 * flap),
            bird_vertex(camera, bird, heading, -8, 5 * side, 0),
        };
        polygon(feather, 4, ochre, 32, false);
        line(wing[1], feather[2], cream);
    }
    const point_t body[] = {
        bird_vertex(camera, bird, heading, -12,0,0), bird_vertex(camera, bird, heading, -3,-6,0),
        bird_vertex(camera, bird, heading, 7,-5,1), bird_vertex(camera, bird, heading, 12,0,1),
        bird_vertex(camera, bird, heading, 7,5,1), bird_vertex(camera, bird, heading, -3,6,0),
    };
    polygon(body, 6, cream, 32, false);
    const point_t head = bird_vertex(camera, bird, heading, 10,0,2 - 3 * bird->dive);
    disk(head.x, head.y, 5, 5, rgb(151, 92, 48), 32);
    const point_t bill[] = {
        bird_vertex(camera, bird, heading, 13,-3,0),
        bird_vertex(camera, bird, heading, 19,0,-6 * bird->dive),
        bird_vertex(camera, bird, heading, 13,3,0),
    };
    polygon(bill, 3, rgb(246, 173, 73), 32, false);
    disk(head.x + heading.x * 2 - heading.y * 2, head.y + heading.y * 2 + heading.x * 2, 1, 1, dark, 32);

    if (ball->phase == POPPED && bird->burst_time < .46f) {
        const int colors[][3] = {{251, 95, 78}, {255, 207, 72}, {97, 230, 199}, {112, 179, 246}, {255, 242, 205}};
        const float t = bird->burst_time / .46f;
        const point_t center = projected(camera, ball->position, ball->height);
        for (int i = 0; i < 13; ++i) {
            const float angle = i * 2.3999632f;
            const float distance = (12 + (41 + i % 4 * 9) * t) * (1 - .25f * t);
            const int *color = colors[i % 5];
            disk(center.x + cosf(angle) * distance, center.y + sinf(angle) * distance + 16 * t * t,
                 i % 3 + 2, 2, rgb(color[0], color[1], color[2]), (1 - t) * 32);
        }
    }
}

static void format_time(char *out, size_t size, uint32_t ms)
{
    snprintf(out, size, "%02lu:%02lu.%02lu", (unsigned long)(ms / 60000),
             (unsigned long)(ms / 1000 % 60), (unsigned long)(ms / 10 % 100));
}

static void level_dots(int level, int y)
{
    for (int i = 0; i < LEVEL_COUNT; ++i) {
        disk(CENTER_X + (i - LEVEL_COUNT / 2) * 11, y, i == level ? 4 : 2, i == level ? 4 : 2,
             i == level ? rgb(245, 229, 140) : rgb(190, 215, 160), i == level ? 32 : 22);
    }
}

static int slider_position(int value, int maximum)
{
    return SLIDER_LEFT + (value * (SLIDER_RIGHT - SLIDER_LEFT) + maximum / 2) / maximum;
}

static void paint_slider(int y, int value, int maximum, int stops)
{
    const int knob = slider_position(value, maximum);
    const color_t active = rgb(189, 217, 124);
    rounded(SLIDER_LEFT, y - 4, SLIDER_RIGHT, y + 4, 4, rgb(86, 116, 87), 32);
    if (knob - SLIDER_LEFT >= 8) rounded(SLIDER_LEFT, y - 4, knob, y + 4, 4, active, 32);
    for (int i = 0; i < stops; ++i) {
        const int x = slider_position(i, stops - 1);
        const char number[] = {'1' + i, '\0'};
        if (x != knob) disk(x, y, 4, 4, x < knob ? active : rgb(155, 181, 133), 32);
        text_at(x, y + 14, number, SMALL, x == knob ? rgb(252, 237, 170) : rgb(169, 197, 152), true);
    }
    disk(knob, y, 11, 11, rgb(250, 243, 211), 32);
}

static void paint_settings(const game_settings_t *settings, const ui_text_t *ui, color_t parchment, color_t green)
{
    const int middle = (LANGUAGE_LEFT + LANGUAGE_RIGHT) / 2;
    const color_t selected = rgb(220, 237, 170), inactive = rgb(39, 73, 52);
    const color_t dark = rgb(25, 55, 33);
    const bool german = settings->language == GERMAN;
    char value[48];
    text_at(CENTER_X, 47, ui->setup, MEDIUM, parchment, true);
    text_at(CENTER_X, 91, ui->language, SMALL, green, true);
    rounded(LANGUAGE_LEFT, LANGUAGE_Y - 18, middle - 4, LANGUAGE_Y + 18, 18, german ? selected : inactive, 32);
    rounded(middle + 4, LANGUAGE_Y - 18, LANGUAGE_RIGHT, LANGUAGE_Y + 18, 18, german ? inactive : selected, 32);
    text_at((LANGUAGE_LEFT + middle - 4) / 2, LANGUAGE_Y - 12, "Deutsch", SMALL, german ? dark : parchment, true);
    text_at((middle + 4 + LANGUAGE_RIGHT) / 2, LANGUAGE_Y - 12, "English", SMALL, german ? parchment : dark, true);

    snprintf(value, sizeof(value), "%s   %d%%", ui->difficulty, settings->difficulty);
    text_at(CENTER_X, 180, value, MEDIUM, parchment, true);
    paint_slider(DIFFICULTY_Y, settings->difficulty, 100, 0);
    text_at(SLIDER_LEFT, DIFFICULTY_Y + 12, ui->easy, SMALL, green, true);
    text_at(SLIDER_RIGHT, DIFFICULTY_Y + 12, ui->hard, SMALL, green, true);

    text_at(CENTER_X, 272, ui->attention, MEDIUM, parchment, true);
    paint_slider(ATTENTION_Y, settings->bird_attention - BIRD_ATTENTION_MIN,
                 BIRD_ATTENTION_MAX - BIRD_ATTENTION_MIN, BIRD_ATTENTION_MAX);
    text_at(CENTER_X, 392, ui->setup_exit, SMALL, green, true);
}

static void paint_menu(screen_t screen, int level, const game_settings_t *settings, const ui_text_t *ui)
{
    const color_t parchment = rgb(250, 243, 211), green = rgb(169, 197, 152);
    for (int y = 0; y < SCREEN_SIZE; ++y) span(0, SCREEN_SIZE - 1, y, rgb(12, 35, 29), 28);
    if (screen == SETTINGS) {
        paint_settings(settings, ui, parchment, green);
        return;
    }
    char value[48];
    text_at(CENTER_X, 48, ui->scores, MEDIUM, parchment, true);
    snprintf(value, sizeof(value), "%02d / %02d   %s", level + 1, LEVEL_COUNT, level_names[settings->language][level]);
    text_at(CENTER_X, 85, value, SMALL, green, true);
    level_dots(level, 120);
    text_at(116, 102, "<", MEDIUM, green, true);
    text_at(350, 102, ">", MEDIUM, green, true);
    const record_t *scores = records_for_level(level);
    if (!scores[0].milliseconds) {
        text_at(CENTER_X, 196, ui->empty, MEDIUM, parchment, true);
        text_at(CENTER_X, 236, ui->entry_hint, SMALL, green, true);
    }
    for (int i = 0; i < RECORDS_PER_LEVEL && scores[i].milliseconds; ++i) {
        const int y = 139 + i * 44;
        rounded(77, y, 389, y + 40, 13, rgb(32, 63, 48), 32);
        snprintf(value, sizeof(value), "%d", i + 1);
        text_at(99, y + 7, value, MEDIUM, i == 0 ? rgb(240, 216, 132) : green, true);
        format_time(value, sizeof(value), scores[i].milliseconds);
        text_at(127, y + 3, value, MEDIUM, parchment, false);
        if (scores[i].date) {
            const unsigned d = scores[i].date, t = scores[i].clock;
            if (settings->language == GERMAN) {
                snprintf(value, sizeof(value), "%02u.%02u.%04u", d % 100, d / 100 % 100, d / 10000);
            } else {
                snprintf(value, sizeof(value), "%04u-%02u-%02u", d / 10000, d / 100 % 100, d % 100);
            }
            text_at(259, y + 1, value, SMALL, green, false);
            snprintf(value, sizeof(value), "%02u:%02u:%02u  %u%%", t / 10000, t / 100 % 100, t % 100,
                     scores[i].difficulty);
            text_at(259, y + 19, value, SMALL, green, false);
        } else {
            text_at(259, y + 8, ui->no_date, SMALL, green, false);
        }
    }
    text_at(CENTER_X, 392, ui->scores_exit, SMALL, green, true);
}

void render_frame(uint16_t *pixels, const uint16_t *landscape, screen_t screen, const course_t *course,
                  const ball_t *ball, const bird_t *bird, axis_t tilt, int level, uint32_t elapsed, int difficulty,
                  int rank, bool motion_ready, const game_settings_t *settings, const char *version)
{
    frame = pixels;
    const color_t parchment = rgb(250, 242, 205);
    const ui_text_t *ui = &ui_text[settings->language];
    char label[48];
    if (screen == SPLASH) {
        memcpy(frame, splash_start, SCREEN_SIZE * SCREEN_SIZE * sizeof(*frame));
        text_at(CENTER_X, 389, ui->splash, SMALL, parchment, true);
        snprintf(label, sizeof(label), "v%s", version);
        text_at(CENTER_X, 421, label, SMALL, rgb(194, 214, 162), true);
        return;
    }
    const size_t frame_bytes = SCREEN_SIZE * SCREEN_SIZE * sizeof(*frame);
    memcpy(frame, landscape, frame_bytes);
    if (screen != PLAYFIELD) {
        paint_menu(screen, level, settings, ui);
        return;
    }
    const float ax = clampf(-tilt.y * .37f + .10f, -.26f, .29f);
    const float ay = clampf(tilt.x * .37f, -.26f, .26f);
    const camera_t camera = {sinf(ax), cosf(ax), sinf(ay), cosf(ay)};
    beam_shadow(course);
    beam_legs(camera, course);
    const bool on_deck = ball->phase == READY || ball->phase == RUNNING || ball->phase == WON;
    const bool visible_ball = ball->phase != POPPED;
    if (!on_deck && visible_ball) {
        const point_t grass = projected(camera, ball->position, 0);
        disk(grass.x + 4, grass.y + 4, 14, 8, rgb(15, 43, 26), 15);
        if (ball->height < BEAM_HEIGHT) paint_ball(camera, ball);
    }
    beam_deck(camera, course, difficulty, false);
    const bool above_bridge = elevated(course, ball->segment) && ball->height > BEAM_HEIGHT + 5;
    const bool between_higher_and_ground = !above_bridge && visible_ball && ball->height >= BEAM_HEIGHT;
    if (between_higher_and_ground && course->bridges) paint_ball(camera, ball);
    if (course->bridges) beam_deck(camera, course, difficulty, true);
    if (on_deck) {
        const point_t shadow = projected(camera, ball->position, ball->height - ball->radius);
        if (above_bridge || !course->bridges) {
            disk(shadow.x + 3, shadow.y + 4, ball->radius, ball->radius * .58f, rgb(43, 22, 18), 17);
        }
    }
    if (visible_ball && (above_bridge || (!course->bridges && (on_deck || ball->height >= BEAM_HEIGHT)))) {
        paint_ball(camera, ball);
    }
    if (level >= FIRST_BIRD_LEVEL) paint_bird(camera, bird, ball);

    rounded(HUD_LEFT + 1, HUD_TOP + 1, HUD_RIGHT - 1, HUD_BOTTOM - 1, 26, rgb(16, 48, 30), 28);
    format_time(label, sizeof(label), elapsed);
    text_at(CENTER_X, HUD_TOP + 2, label, LARGE, ball->phase == WON ? rgb(247, 224, 129) : parchment, true);
    snprintf(label, sizeof(label), "%02d  %s", level + 1, level_names[settings->language][level]);
    text_at(CENTER_X, HUD_TOP + 45, label, SMALL, rgb(206, 229, 169), true);
    const char *hint = NULL;
    if (ball->phase == READY) hint = motion_ready ? ui->start : ui->motion_missing;
    if (ball->phase == FELL) hint = ui->fall;
    if (ball->phase == POPPED) hint = ui->peck;
    if (ball->phase == WON) {
        if (rank > 0) {
            snprintf(label, sizeof(label), ui->rank, rank);
            hint = label;
        } else {
            hint = rank < 0 ? ui->unsaved : ui->finish;
        }
    }
    if (hint) {
        rounded(94, 373, 372, 402, 14, rgb(19, 51, 30), 26);
        text_at(CENTER_X, 375, hint, SMALL, parchment, true);
    }
    level_dots(level, 415);
    if (ball->phase == READY) {
        text_at(CENTER_X, 427, level >= FIRST_BIRD_LEVEL ? ui->keep_moving : ui->swipe,
                SMALL, rgb(232, 241, 202), true);
    }
}
