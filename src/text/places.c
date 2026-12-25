#include "places.h"

#include "allocate.h"

#include <string.h>

// A screen shows fewer lines than this. The least recently used one makes room.
enum { LINE_LIMIT = 64, PLACE_LIMIT = 64 };

// Offsets count from the start of the line, so edits above it don't change them.
typedef struct {
    int owners;
    int tab_width;
    size_t count;
    Place places[PLACE_LIMIT];
} Line;

typedef struct {
    size_t start;
    Line *line;
} Entry;

struct Places {
    size_t count;
    Entry entries[LINE_LIMIT]; // Most recently used first.
};

static void release(Line *line) {
    if (--line->owners == 0) {
        free(line);
    }
}

static void remove_entry(Places *places, size_t index) {
    release(places->entries[index].line);
    places->count--;
    memmove(&places->entries[index], &places->entries[index + 1], (places->count - index) * sizeof *places->entries);
}

// Makes sure that changing this line can't be seen by a copy.
static Line *own(Entry *entry) {
    if (entry->line->owners > 1) {
        Line *line = allocate(sizeof *line);
        *line = *entry->line;
        line->owners = 1;
        entry->line->owners--;
        entry->line = line;
    }

    return entry->line;
}

Places *places_new(void) {
    Places *places = allocate(sizeof *places);
    places->count = 0;

    return places;
}

Places *places_copy(const Places *places) {
    Places *copy = allocate(sizeof *copy);
    copy->count = places->count;
    memcpy(copy->entries, places->entries, places->count * sizeof *places->entries);

    for (size_t i = 0; i < copy->count; i++) {
        copy->entries[i].line->owners++;
    }

    return copy;
}

void places_free(Places *places) {
    for (size_t i = 0; i < places->count; i++) {
        release(places->entries[i].line);
    }

    free(places);
}

void places_edit(Places *places, size_t start, size_t end, size_t length) {
    // A place depends on the text before it and on the one code point after it,
    // which decides whether a new character begins there.
    enum { LONGEST_CODE_POINT = 4 };

    for (size_t i = places->count; i > 0; i--) {
        Entry *entry = &places->entries[i - 1];

        if (end < entry->start) {
            // The newline before this line is still there, so the line only moved.
            entry->start = entry->start - (end - start) + length;
            continue;
        }

        size_t kept = 0;

        if (start >= entry->start) {
            size_t within = start - entry->start;
            kept = entry->line->count;

            while (kept > 0 && entry->line->places[kept - 1].offset + LONGEST_CODE_POINT > within) {
                kept--;
            }
        }

        if (kept == 0) {
            remove_entry(places, i - 1);
        } else if (kept < entry->line->count) {
            own(entry)->count = kept;
        }
    }
}

// The line's entry, moved to the front, or NULL.
static Entry *entry_of(Places *places, size_t line_start, int tab_width) {
    for (size_t i = 0; i < places->count; i++) {
        Entry entry = places->entries[i];

        if (entry.start != line_start) {
            continue;
        }

        if (entry.line->tab_width != tab_width) {
            remove_entry(places, i);
            return NULL;
        }

        memmove(&places->entries[1], &places->entries[0], i * sizeof entry);
        places->entries[0] = entry;

        return &places->entries[0];
    }

    return NULL;
}

// Drops the place that is least missed. The further one is from `offset`, the less
// a gap there matters, so places end up dense nearby and sparse far away.
static void thin(Line *line, size_t offset) {
    size_t least = 0;
    double least_worth = 0;

    for (size_t i = 0; i < line->count; i++) {
        size_t place = line->places[i].offset;
        size_t before = i > 0 ? line->places[i - 1].offset : 0;
        size_t after = i + 1 < line->count ? line->places[i + 1].offset : place;
        size_t distance = place < offset ? offset - place : place - offset;
        double worth = (double)(after - before) / (double)(distance + 1);

        if (i == 0 || worth < least_worth) {
            least = i;
            least_worth = worth;
        }
    }

    line->count--;
    memmove(&line->places[least], &line->places[least + 1], (line->count - least) * sizeof *line->places);
}

// Where a place at `offset` belongs.
static size_t index_of(const Line *line, size_t offset) {
    size_t index = line->count;

    while (index > 0 && line->places[index - 1].offset > offset) {
        index--;
    }

    return index;
}

void places_add(Places *places, size_t line_start, int tab_width, size_t gap, Place place) {
    size_t offset = place.offset - line_start;

    if (offset < gap) {
        return;
    }

    Entry *entry = entry_of(places, line_start, tab_width);

    if (!entry) {
        if (places->count == LINE_LIMIT) {
            remove_entry(places, LINE_LIMIT - 1);
        }

        Line *line = allocate(sizeof *line);
        line->owners = 1;
        line->tab_width = tab_width;
        line->count = 0;
        memmove(&places->entries[1], &places->entries[0], places->count * sizeof *places->entries);
        places->entries[0] = (Entry){line_start, line};
        places->count++;
        entry = &places->entries[0];
    }

    size_t index = index_of(entry->line, offset);
    const Place *next = &entry->line->places[index];

    if ((index > 0 && offset - next[-1].offset < gap) || (index < entry->line->count && next->offset - offset < gap)) {
        return;
    }

    Line *line = own(entry);

    if (line->count == PLACE_LIMIT) {
        thin(line, offset);
        index = index_of(line, offset);
    }

    memmove(&line->places[index + 1], &line->places[index], (line->count - index) * sizeof *line->places);
    line->places[index] = (Place){offset, place.column};
    line->count++;
}

Place places_find(Places *places, size_t line_start, int tab_width, size_t offset_limit, size_t column_limit) {
    const Entry *entry = entry_of(places, line_start, tab_width);

    for (size_t i = entry ? entry->line->count : 0; i > 0; i--) {
        Place place = entry->line->places[i - 1];

        if (line_start + place.offset <= offset_limit && place.column <= column_limit) {
            return (Place){line_start + place.offset, place.column};
        }
    }

    return (Place){line_start, 0};
}
