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
// Cuts everything from the first item on to a box at 0, 0. Characters that stick out go away as a whole.
void frame_clip(Frame *frame, size_t first, float width, float height);
// Moves everything from the first item on.
void frame_move(Frame *frame, size_t first, float x, float y);
// Makes every character from the first item on bold.
void frame_bold(Frame *frame, size_t first);
void frame_character(Frame *frame, float x, float y, float width, float height, uint32_t color, const char *text,
                     size_t length);
// Draws a character of seti.ttf, or one of the arrows, in the middle of the box. These look like icons nowhere else.
#define ICON_CLOSED "\u25B8"
#define ICON_OPEN "\u25BE"
void frame_icon(Frame *frame, float x, float y, float width, float height, uint32_t color, const char *icon);
