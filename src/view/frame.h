#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    float x;
    float y;
    float width;
    float height;
    uint32_t color;
    uint32_t text;
    uint32_t text_length;
    bool bold;
    bool icon;
} DrawItem;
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
// These two change everything from the first item on.
void frame_move(Frame *frame, size_t first, float x, float y);
void frame_bold(Frame *frame, size_t first);
void frame_character(Frame *frame, float x, float y, float width, float height, uint32_t color, const char *text,
                     size_t length);
// The icon is the name of a file in the icons folder of Swan's resources.
void frame_icon(Frame *frame, float x, float y, float width, float height, uint32_t color, const char *icon);
