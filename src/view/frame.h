#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    ICON_NONE,
    ICON_ARROW,
    ICON_FILE_ICONS,
    ICON_FONT_AWESOME,
    ICON_DEVICONS,
    ICON_MFIZZ,
    ICON_OCTICONS,
    ICON_FONT_COUNT,
} IconFont;
typedef struct {
    IconFont font;
    const char *character;
} Icon;
typedef struct {
    float x;
    float y;
    float width;
    float height;
    uint32_t color;
    uint32_t text;
    uint32_t text_length;
    bool bold;
    uint8_t icon; // An IconFont.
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
// Fills the box as far as its shape allows. An arrow is one of these characters.
#define ARROW_CLOSED "\u25B8"
#define ARROW_OPEN "\u25BE"
void frame_icon(Frame *frame, float x, float y, float width, float height, uint32_t color, Icon icon);
