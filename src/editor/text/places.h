#pragma once

#include <stddef.h>

typedef struct {
    size_t offset;
    size_t column;
} Place;
typedef struct Places Places;
Places *places_new(void);
Places *places_copy(const Places *places);
void places_free(Places *places);
void places_edit(Places *places, size_t start, size_t end, size_t length);
void places_add(Places *places, size_t line_start, int tab_width, size_t gap, Place place);
Place places_find(Places *places, size_t line_start, int tab_width, size_t offset_limit, size_t column_limit);
