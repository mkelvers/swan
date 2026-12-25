#pragma once

#include <stddef.h>
#include <stdint.h>

// One thing to draw, in points from the top left. Without text it is a filled
// rectangle. With text it is one character, set in a cell of that size.
typedef struct {
    float x;
    float y;
    float width;
    float height;
    uint32_t color;
    uint32_t text;
    uint32_t text_length;
} DrawItem;

// Everything on screen, drawn in order. `text` of an item is an offset into `text`.
typedef struct {
    DrawItem *items;
    size_t count;
    size_t capacity;
    char *text;
    size_t text_length;
    size_t text_capacity;
    uint32_t background;
} Frame;

void frame_begin(Frame *frame, uint32_t background);
void frame_free(Frame *frame);

void frame_rectangle(Frame *frame, float x, float y, float width, float height, uint32_t color);
void frame_character(Frame *frame, float x, float y, float width, float height, uint32_t color, const char *text,
                     size_t length);
