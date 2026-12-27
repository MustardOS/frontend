#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "artwork.h"

#define VALUE_LIMIT  4096
#define POINT_LIMIT  65536
#define NUMBER_LIMIT 65536

typedef struct {
    int x;
    int y;
    int ring;
} point;

typedef struct {
    int width;
    int height;
    unsigned char *pixels;
    int colour;
    int pattern;
    int gap;
    int pen_x;
    int pen_y;
} canvas;

static const unsigned char shades[artwork_colours][3] = {{255, 255, 255}, {0, 0, 0}, {0, 60, 230}, {128, 128, 128}};

static void plot(const canvas *art, const int x, const int y) {
    if (x < 0 || y < 0 || x >= art->width || y >= art->height) return;
    art->pixels[(size_t) y * (size_t) art->width + (size_t) x] = (unsigned char) art->colour;
}

static void fill(const canvas *art, const int x, const int y) {
    if (x < 0 || y < 0 || x >= art->width || y >= art->height) return;
    const int solid = art->pattern == 0 || (art->pattern == 1 && ((x + y) & 1) == 0)
                      || (art->pattern == 2 && (x & 1) == 0 && (y & 1) == 0);
    art->pixels[(size_t) y * (size_t) art->width + (size_t) x] = (unsigned char) (solid ? art->colour : art->gap);
}

static void draw_line(const canvas *art, int x, int y, const int to_x, const int to_y) {
    const int step_x = x < to_x ? 1 : -1;
    const int step_y = y < to_y ? 1 : -1;
    const int span_x = abs(to_x - x);
    const int span_y = -abs(to_y - y);
    int error = span_x + span_y;

    for (;;) {
        plot(art, x, y);
        if (x == to_x && y == to_y) return;
        const int twice = error * 2;
        if (twice >= span_y) {
            error += span_y;
            x += step_x;
        }
        if (twice <= span_x) {
            error += span_x;
            y += step_y;
        }
    }
}

static int64_t square_root(const int64_t value) {
    int64_t low = 0;
    int64_t high = INT_MAX;
    while (low < high) {
        const int64_t middle = low + (high - low + 1) / 2;
        if (middle * middle <= value)
            low = middle;
        else
            high = middle - 1;
    }
    return low;
}

static int ellipse_reach(const int along, const int radius, const int other) {
    if (radius <= 0) return other;
    const int64_t left = (int64_t) radius * radius - (int64_t) along * along;
    const int64_t scaled = square_root(left * other * other * 4) / radius;
    return (int) ((scaled + 1) / 2);
}

static void draw_ellipse(const canvas *art, const int x, const int y, const int radius_x, const int radius_y) {
    if (radius_x < 0 || radius_y < 0) return;

    for (int i = 0; i <= radius_x; i++) {
        const int reach = ellipse_reach(i, radius_x, radius_y);
        plot(art, x + i, y + reach);
        plot(art, x - i, y + reach);
        plot(art, x + i, y - reach);
        plot(art, x - i, y - reach);
    }
    for (int i = 0; i <= radius_y; i++) {
        const int reach = ellipse_reach(i, radius_y, radius_x);
        plot(art, x + reach, y + i);
        plot(art, x - reach, y + i);
        plot(art, x + reach, y - i);
        plot(art, x - reach, y - i);
    }
}

static void draw_box(const canvas *art, const int x, const int y, const int width, const int height) {
    if (width <= 0 || height <= 0) return;
    draw_line(art, x, y, x + width - 1, y);
    draw_line(art, x, y + height - 1, x + width - 1, y + height - 1);
    draw_line(art, x, y, x, y + height - 1);
    draw_line(art, x + width - 1, y, x + width - 1, y + height - 1);
}

static int compare_ints(const void *left, const void *right) {
    const int a = *(const int *) left;
    const int b = *(const int *) right;
    return (a > b) - (a < b);
}

static void fill_polygon(const canvas *art, const point *points, const int count) {
    if (count < 3) return;

    int *crossings = malloc((size_t) count * sizeof(*crossings));
    if (!crossings) return;

    for (int y = 0; y < art->height; y++) {
        int found = 0;
        for (int start = 0; start < count;) {
            int end = start;
            while (end < count && points[end].ring == points[start].ring)
                end++;
            for (int i = start; i < end; i++) {
                const point *a = &points[i];
                const point *b = &points[i + 1 < end ? i + 1 : start];
                if ((a->y <= y) == (b->y <= y)) continue;
                crossings[found++] = a->x + (int) ((int64_t) (y - a->y) * (b->x - a->x) / (b->y - a->y));
            }
            start = end;
        }

        qsort(crossings, (size_t) found, sizeof(*crossings), compare_ints);
        for (int i = 0; i + 1 < found; i += 2) {
            const int from = crossings[i] < 0 ? 0 : crossings[i];
            const int to = crossings[i + 1] >= art->width ? art->width - 1 : crossings[i + 1];
            for (int x = from; x <= to; x++)
                fill(art, x, y);
        }
    }

    free(crossings);
}

static void flood(const canvas *art, const int x, const int y) {
    if (x < 0 || y < 0 || x >= art->width || y >= art->height) return;

    const int width = art->width;
    const int total = width * art->height;
    int *queue = malloc((size_t) total * sizeof(*queue));
    unsigned char *seen = calloc((size_t) total, 1);
    if (!queue || !seen) {
        free(queue);
        free(seen);
        return;
    }

    const int seed = y * width + x;
    const unsigned char wanted = art->pixels[seed];
    int tail = 0;
    queue[tail++] = seed;
    seen[seed] = 1;

    for (int head = 0; head < tail; head++) {
        const int at = queue[head];
        const int column = at % width;
        const int around[4] = {
            column > 0 ? at - 1 : -1, column < width - 1 ? at + 1 : -1, at - width, at + width < total ? at + width : -1
        };
        for (int i = 0; i < 4; i++) {
            const int next = around[i];
            if (next < 0 || seen[next] || art->pixels[next] != wanted) continue;
            seen[next] = 1;
            queue[tail++] = next;
        }
    }

    for (int i = 0; i < tail; i++)
        fill(art, queue[i] % width, queue[i] / width);

    free(queue);
    free(seen);
}

static int is_letter(const char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static const char *read_number(const char *cursor, int *value, int *ring) {
    while (*cursor && !is_letter(*cursor)) {
        if (*cursor == '/') ++*ring;
        if ((*cursor >= '0' && *cursor <= '9') || (*cursor == '-' && cursor[1] >= '0' && cursor[1] <= '9')) {
            char *end = NULL;
            const long parsed = strtol(cursor, &end, 10);
            *value = parsed < -VALUE_LIMIT ? -VALUE_LIMIT : parsed > VALUE_LIMIT ? VALUE_LIMIT : (int) parsed;
            return end;
        }
        cursor++;
    }
    return NULL;
}

static const char *run_points(canvas *art, const char command, const char *cursor) {
    int count = 0;
    int capacity = 0;
    int ring = 0;
    point *points = NULL;

    for (;;) {
        point next = {0};
        const char *after = read_number(cursor, &next.x, &ring);
        if (!after) break;
        next.ring = ring;
        after = read_number(after, &next.y, &ring);
        if (!after) break;
        cursor = after;

        if (command == 'D') plot(art, next.x, next.y);
        if (command == 'L') draw_line(art, art->pen_x, art->pen_y, next.x, next.y);
        if (command == 'M' || command == 'L') {
            art->pen_x = next.x;
            art->pen_y = next.y;
        }
        if (command != 'P' || count >= POINT_LIMIT) continue;

        if (count >= capacity) {
            capacity = capacity ? capacity * 2 : 64;
            point *grown = realloc(points, (size_t) capacity * sizeof(*grown));
            if (!grown) break;
            points = grown;
        }
        points[count++] = next;
    }

    if (command == 'P') fill_polygon(art, points, count);
    free(points);

    while (*cursor && !is_letter(*cursor))
        cursor++;
    return cursor;
}

static const char *run_values(canvas *art, const char command, const char *cursor) {
    int values[4] = {0};
    int count = 0;
    int ring = 0;

    for (;;) {
        int value = 0;
        const char *after = read_number(cursor, &value, &ring);
        if (!after) break;
        if (count < 4) values[count++] = value;
        cursor = after;
    }
    while (*cursor && !is_letter(*cursor))
        cursor++;

    if (command == 'C' && count >= 1 && values[0] >= 0 && values[0] < artwork_colours) art->colour = values[0];
    if (command == 'T' && count >= 1 && values[0] >= 0 && values[0] <= 2) {
        art->pattern = values[0];
        art->gap = count >= 2 && values[1] >= 0 && values[1] < artwork_colours ? values[1] : artwork_paper;
    }
    if (command == 'R' && count >= 4) draw_box(art, values[0], values[1], values[2], values[3]);
    if (command == 'E' && count >= 4) draw_ellipse(art, values[0], values[1], values[2], values[3]);
    if (command == 'F' && count >= 2) flood(art, values[0], values[1]);
    return cursor;
}

static unsigned char *export_image(const canvas *art, const int scale, const int reversed, size_t *size) {
    const int width = art->width * scale;
    const int height = art->height * scale;
    char header[64];
    const int header_size = snprintf(header, sizeof(header), "P6\n%d %d\n255\n", width, height);
    const size_t row_bytes = (size_t) width * 3;

    unsigned char *image = malloc((size_t) header_size + row_bytes * (size_t) height);
    if (!image) return NULL;
    memcpy(image, header, (size_t) header_size);

    unsigned char *row = image + header_size;
    for (int y = 0; y < art->height; y++) {
        const unsigned char *source = art->pixels + (size_t) y * (size_t) art->width;
        unsigned char *out = row;
        for (int x = 0; x < art->width; x++) {
            const unsigned char *shade = shades[source[x]];
            for (int i = 0; i < scale; i++)
                for (int channel = 0; channel < 3; channel++)
                    *out++ = reversed ? (unsigned char) (255 - shade[channel]) : shade[channel];
        }
        for (int i = 1; i < scale; i++)
            memcpy(row + (size_t) i * row_bytes, row, row_bytes);
        row += (size_t) scale * row_bytes;
    }

    *size = (size_t) header_size + row_bytes * (size_t) height;
    return image;
}

unsigned char *artwork_render(
    const int width, const int height, const char *commands, const int scale, const int reversed, size_t *size
) {
    *size = 0;
    if (!commands || width <= 0 || height <= 0 || width > ARTWORK_MAX_SIDE || height > ARTWORK_MAX_SIDE) return NULL;

    canvas art = {width, height, calloc((size_t) width * (size_t) height, 1), artwork_ink, 0, artwork_paper, 0, 0};
    if (!art.pixels) return NULL;

    const char *cursor = commands;
    int steps = 0;
    while (*cursor && steps++ < NUMBER_LIMIT) {
        const char command = *cursor++;
        if (command == 'M' || command == 'L' || command == 'D' || command == 'P')
            cursor = run_points(&art, command, cursor);
        else if (is_letter(command))
            cursor = run_values(&art, command, cursor);
    }

    unsigned char *image = export_image(&art, scale < 1 ? 1 : scale, reversed, size);
    free(art.pixels);
    return image;
}
