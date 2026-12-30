#include "places.h"

#include "allocate.h"

#include <stdbool.h>
#include <string.h>

// All lines of a tall screen should fit, or each frame walks through them again. The history has a copy for every step,
// so that only has the longer ones of the lines used last, with a few places of each.
enum {
    LINE_LIMIT = 256,
    COPY_LINES = 64,
    COPY_BYTES = 4096,
    COPY_PARTS = 64,
    COPY_NEAR = 4,
    COPY_PLACES = COPY_PARTS + 2 * COPY_NEAR + 2,
};

// Copies share these for as long as nobody changes them. One with more than COPY_PLACES is never shared.
typedef struct Set Set;
struct Set {
    int owners;
    int tab_width;
    size_t count;
    size_t capacity;
    size_t recent; // Where the last place was found, which is close to what the view shows.
    Set *few;      // What copies get in place of this one, or NULL.
    Place places[]; // Counted from the start of the line.
};

typedef struct {
    size_t start;
    Set *set;
} Line;

struct Places {
    size_t count;
    size_t capacity;
    Line *lines; // Most recently used first.
};

static Set *new_set(int tab_width, size_t capacity) {
    Set *set = allocate(sizeof *set + capacity * sizeof *set->places);
    *set = (Set){.owners = 1, .tab_width = tab_width, .capacity = capacity};

    return set;
}

static void release(Set *set) {
    if (!set || --set->owners > 0) {
        return;
    }

    release(set->few);
    free(set);
}

// Makes room to change it.
static Set *own(Line *line, size_t capacity) {
    Set *set = line->set;

    if (set->owners > 1) {
        capacity = capacity > set->count ? capacity : set->count;
        line->set = new_set(set->tab_width, capacity);
        line->set->count = set->count;
        line->set->recent = set->recent;
        memcpy(line->set->places, set->places, set->count * sizeof *set->places);
        release(set);
    } else if (capacity > set->capacity) {
        capacity = capacity > set->capacity * 2 ? capacity : set->capacity * 2;
        line->set = reallocate(set, sizeof *set + capacity * sizeof *set->places);
        line->set->capacity = capacity;
    }

    release(line->set->few);
    line->set->few = NULL;

    return line->set;
}

static void remove_line(Places *places, size_t index) {
    release(places->lines[index].set);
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
        release(places->lines[i].set);
    }

    free(places->lines);
    free(places);
}

// How many places are at or before the offset, and at or before the column.
static size_t count_until(const Set *set, size_t offset, size_t column) {
    size_t low = 0;
    size_t high = set->count;

    while (low < high) {
        size_t middle = (low + high) / 2;

        if (set->places[middle].offset <= offset && set->places[middle].column <= column) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

// The first place in each part of the line, the last one, and in a very long line those around the view. As the parts
// depend only on the length, doing it again after undo doesn't lose any more.
static Set *few_of(Set *set) {
    size_t part = set->places[set->count - 1].offset / COPY_PARTS + 1;
    // Otherwise the parts are close enough, and scrolling sideways would make a new one for every line.
    bool wide = part > COPY_BYTES;

    if (set->few && (!wide || set->few->recent == set->recent)) {
        return set->few;
    }

    Set *few = new_set(set->tab_width, COPY_PLACES);
    size_t recent = count_until(set, set->recent, SIZE_MAX);

    for (size_t i = 0; i < set->count; i++) {
        bool first = i == 0 || set->places[i].offset / part != set->places[i - 1].offset / part;
        bool near = wide && i + COPY_NEAR >= recent && i < recent + COPY_NEAR;

        if (first || near || i == set->count - 1) {
            few->places[few->count++] = set->places[i];
        }
    }

    few->recent = set->recent;
    release(set->few);
    set->few = few;

    return few;
}

Places *places_copy(const Places *places) {
    Line lines[COPY_LINES];
    size_t count = 0;

    for (size_t i = 0; i < places->count && count < COPY_LINES; i++) {
        Line line = places->lines[i];

        if (line.set->places[line.set->count - 1].offset >= COPY_BYTES) {
            line.set = line.set->count > COPY_PLACES ? few_of(line.set) : line.set;
            line.set->owners++;
            lines[count++] = line;
        }
    }

    if (count == 0) {
        return NULL;
    }

    Places *copy = places_new();
    copy->count = copy->capacity = count;
    copy->lines = allocate(count * sizeof *lines);
    memcpy(copy->lines, lines, count * sizeof *lines);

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
        size_t kept = within > LONGEST_CODE_POINT ? count_until(line->set, within - LONGEST_CODE_POINT, SIZE_MAX) : 0;

        if (kept == 0) {
            remove_line(places, i - 1);
        } else if (kept < line->set->count) {
            own(line, 0)->count = kept;
        }
    }
}

static Line *line_of(Places *places, size_t start, int tab_width) {
    for (size_t i = 0; i < places->count; i++) {
        Line line = places->lines[i];

        if (line.start != start || line.set->tab_width != tab_width) {
            continue;
        }

        memmove(&places->lines[1], &places->lines[0], i * sizeof line);
        places->lines[0] = line;

        return &places->lines[0];
    }

    return NULL;
}

static Line *add_line(Places *places, size_t start, int tab_width) {
    if (places->count == LINE_LIMIT) {
        remove_line(places, LINE_LIMIT - 1);
    }

    if (places->count == places->capacity) {
        places->capacity = places->capacity ? places->capacity * 2 : 4;
        places->lines = reallocate(places->lines, places->capacity * sizeof *places->lines);
    }

    memmove(&places->lines[1], &places->lines[0], places->count * sizeof *places->lines);
    places->lines[0] = (Line){start, new_set(tab_width, 4)};
    places->count++;

    return &places->lines[0];
}

void places_add(Places *places, size_t line_start, int tab_width, size_t gap, Place place) {
    size_t offset = place.offset - line_start;

    if (offset < gap) {
        return;
    }

    Line *line = line_of(places, line_start, tab_width);
    line = line ? line : add_line(places, line_start, tab_width);
    Set *set = line->set;
    size_t index = count_until(set, offset, SIZE_MAX);

    if ((index > 0 && offset - set->places[index - 1].offset < gap) ||
        (index < set->count && set->places[index].offset - offset < gap)) {
        return;
    }

    set = own(line, set->count + 1);
    memmove(&set->places[index + 1], &set->places[index], (set->count - index) * sizeof *set->places);
    set->places[index] = (Place){offset, place.column};
    set->count++;
}

void places_restore(Places *places, const Places *source, size_t start, size_t end, size_t gap) {
    for (size_t i = source->count; i > 0; i--) {
        Line line = source->lines[i - 1];

        if (line.start > end) {
            continue;
        }

        size_t first = start > line.start ? count_until(line.set, start - line.start, SIZE_MAX) : 0;

        for (size_t j = first; j < line.set->count; j++) {
            Place place = {line.start + line.set->places[j].offset, line.set->places[j].column};
            places_add(places, line.start, line.set->tab_width, gap, place);
        }
    }
}

Place places_find(Places *places, size_t line_start, int tab_width, size_t offset_limit, size_t column_limit) {
    Line *line = offset_limit >= line_start ? line_of(places, line_start, tab_width) : NULL;
    size_t count = line ? count_until(line->set, offset_limit - line_start, column_limit) : 0;

    if (count == 0) {
        return (Place){line_start, 0};
    }

    Place place = line->set->places[count - 1];

    if (line->set->owners == 1) {
        line->set->recent = place.offset;
    }

    return (Place){line_start + place.offset, place.column};
}
