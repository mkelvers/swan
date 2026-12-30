#include "places.h"

#include "allocate.h"

#include <string.h>

// All lines of a tall screen should fit, or each frame walks through them again.
enum { LINE_LIMIT = 256 };

typedef struct {
    size_t start;
    int tab_width;
    size_t count;
    size_t capacity;
    size_t recent; // Where the last place was found, which is close to what the view shows.
    Place *places; // Counted from the start of the line.
} Line;

struct Places {
    size_t count;
    size_t capacity;
    Line *lines; // Most recently used first.
};

static void remove_line(Places *places, size_t index) {
    free(places->lines[index].places);
    places->count--;
    memmove(&places->lines[index], &places->lines[index + 1], (places->count - index) * sizeof *places->lines);
}

Places *places_new(void) {
    Places *places = allocate(sizeof *places);
    *places = (Places){0};

    return places;
}

void places_free(Places *places) {
    for (size_t i = 0; i < places->count; i++) {
        free(places->lines[i].places);
    }

    free(places->lines);
    free(places);
}

// How many places are at or before the offset, and at or before the column.
static size_t count_until(const Line *line, size_t offset, size_t column) {
    size_t low = 0;
    size_t high = line->count;

    while (low < high) {
        size_t middle = (low + high) / 2;

        if (line->places[middle].offset <= offset && line->places[middle].column <= column) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

Places *places_copy(const Places *places) {
    // Shorter lines are walked again in no time.
    enum { SHORTEST = 32, SPREAD = 64, NEAR = 4 };
    size_t total = 0;
    size_t lines = 0;

    for (size_t i = 0; i < places->count; i++) {
        if (places->lines[i].count >= SHORTEST) {
            total += places->lines[i].count;
            lines++;
        }
    }

    if (lines == 0) {
        return NULL;
    }

    Places *copy = places_new();
    copy->capacity = lines;
    copy->lines = allocate(lines * sizeof *copy->lines);
    size_t step = total / SPREAD + 1;

    for (size_t i = 0; i < places->count; i++) {
        const Line *line = &places->lines[i];

        if (line->count < SHORTEST) {
            continue;
        }

        Line *kept = &copy->lines[copy->count++];
        size_t recent = count_until(line, line->recent, SIZE_MAX);
        *kept = *line;
        kept->count = 0;
        kept->capacity = line->count / step + 2 * NEAR + 1;
        kept->places = allocate(kept->capacity * sizeof *kept->places);

        for (size_t j = 0; j < line->count; j++) {
            if ((line->count - 1 - j) % step == 0 || (j + NEAR >= recent && j < recent + NEAR)) {
                kept->places[kept->count++] = line->places[j];
            }
        }
    }

    return copy;
}

void places_edit(Places *places, size_t start, size_t end, size_t length) {
    // A place depends on the text before it and on the one code point after it,
    // which decides whether a new character begins there.
    enum { LONGEST_CODE_POINT = 4 };

    for (size_t i = places->count; i > 0; i--) {
        Line *line = &places->lines[i - 1];

        if (end < line->start) {
            // The newline before this line is still there, so the line only moved.
            line->start = line->start - (end - start) + length;
            continue;
        }

        size_t within = start > line->start ? start - line->start : 0;
        line->count = within > LONGEST_CODE_POINT ? count_until(line, within - LONGEST_CODE_POINT, SIZE_MAX) : 0;

        if (line->count == 0) {
            remove_line(places, i - 1);
        }
    }
}

static Line *line_of(Places *places, size_t start, int tab_width) {
    for (size_t i = 0; i < places->count; i++) {
        Line line = places->lines[i];

        if (line.start != start || line.tab_width != tab_width) {
            continue;
        }

        memmove(&places->lines[1], &places->lines[0], i * sizeof line);
        places->lines[0] = line;

        return &places->lines[0];
    }

    return NULL;
}

void places_add(Places *places, size_t line_start, int tab_width, size_t gap, Place place) {
    size_t offset = place.offset - line_start;

    if (offset < gap) {
        return;
    }

    Line *line = line_of(places, line_start, tab_width);

    if (!line) {
        if (places->count == LINE_LIMIT) {
            remove_line(places, LINE_LIMIT - 1);
        }

        if (places->count == places->capacity) {
            places->capacity = places->capacity ? places->capacity * 2 : 4;
            places->lines = reallocate(places->lines, places->capacity * sizeof *places->lines);
        }

        memmove(&places->lines[1], &places->lines[0], places->count * sizeof *places->lines);
        places->lines[0] = (Line){.start = line_start, .tab_width = tab_width};
        places->count++;
        line = &places->lines[0];
    }

    size_t index = count_until(line, offset, SIZE_MAX);

    if ((index > 0 && offset - line->places[index - 1].offset < gap) ||
        (index < line->count && line->places[index].offset - offset < gap)) {
        return;
    }

    if (line->count == line->capacity) {
        line->capacity = line->capacity ? line->capacity * 2 : 4;
        line->places = reallocate(line->places, line->capacity * sizeof *line->places);
    }

    memmove(&line->places[index + 1], &line->places[index], (line->count - index) * sizeof *line->places);
    line->places[index] = (Place){offset, place.column};
    line->count++;
}

void places_restore(Places *places, const Places *source, size_t start, size_t end, size_t gap) {
    for (size_t i = source->count; i > 0; i--) {
        const Line *line = &source->lines[i - 1];

        if (line->start > end) {
            continue;
        }

        size_t first = start > line->start ? count_until(line, start - line->start, SIZE_MAX) : 0;

        for (size_t j = first; j < line->count; j++) {
            Place place = {line->start + line->places[j].offset, line->places[j].column};
            places_add(places, line->start, line->tab_width, gap, place);
        }
    }
}

Place places_find(Places *places, size_t line_start, int tab_width, size_t offset_limit, size_t column_limit) {
    Line *line = offset_limit >= line_start ? line_of(places, line_start, tab_width) : NULL;
    size_t count = line ? count_until(line, offset_limit - line_start, column_limit) : 0;

    if (count == 0) {
        return (Place){line_start, 0};
    }

    Place place = line->places[count - 1];
    line->recent = place.offset;

    return (Place){line_start + place.offset, place.column};
}
