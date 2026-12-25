#pragma once

#include <stddef.h>

// Finding a column means walking its line from the start. This remembers places
// along the long lines in use, so that a walk can begin near where it is going.

// The start of a character and the column it is shown at.
typedef struct {
    size_t offset;
    size_t column;
} Place;

typedef struct Places Places;

Places *places_new(void);

// Copies are cheap: they share each line until one of the two changes it.
Places *places_copy(const Places *places);
void places_free(Places *places);

// Call when [start, end) is replaced by `length` bytes. Forgets the places this could
// change and moves the ones on later lines.
void places_edit(Places *places, size_t start, size_t end, size_t length);

// Nothing nearer than `gap` to the start of the line or to another place is kept.
void places_add(Places *places, size_t line_start, int tab_width, size_t gap, Place place);

// The furthest place within both limits, or the start of the line.
Place places_find(Places *places, size_t line_start, int tab_width, size_t offset_limit, size_t column_limit);
