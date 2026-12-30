#pragma once

#include <stddef.h>

typedef struct {
    size_t offset;
    size_t column;
} Place;
typedef struct Places Places;
// Given as the tab width, it makes the columns count UTF-16 units.
#define UTF16_UNITS 0
Places *places_new(void);
// Has a few places of each of the lines used last, and is NULL if there are none.
Places *places_copy(const Places *places);
void places_free(Places *places);
void places_edit(Places *places, size_t start, size_t end, size_t length);
void places_add(Places *places, size_t line_start, int tab_width, size_t gap, Place place);
// Adds what the source has after the start of a change, in the lines that the change touched.
void places_restore(Places *places, const Places *source, size_t start, size_t end, size_t gap);
Place places_find(Places *places, size_t line_start, int tab_width, size_t offset_limit, size_t column_limit);
