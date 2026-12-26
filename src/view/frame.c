#include "frame.h"

#include "editor/text/allocate.h"

#include <math.h>
#include <string.h>

void frame_begin(Frame *frame, uint32_t background) {
    frame->count = 0;
    frame->text_length = 0;
    frame->background = background;
}

void frame_free(Frame *frame) {
    free(frame->items);
    free(frame->text);
    *frame = (Frame){0};
}

static void push(Frame *frame, DrawItem item) {
    if (frame->count == frame->capacity) {
        frame->capacity = frame->capacity ? frame->capacity * 2 : 1024;
        frame->items = reallocate(frame->items, frame->capacity * sizeof *frame->items);
    }

    frame->items[frame->count++] = item;
}

void frame_rectangle(Frame *frame, float x, float y, float width, float height, uint32_t color) {
    push(frame, (DrawItem){.x = x, .y = y, .width = width, .height = height, .color = color});
}

void frame_character(Frame *frame, float x, float y, float width, float height, uint32_t color, const char *text,
                     size_t length) {
    if (frame->text_length + length > frame->text_capacity) {
        frame->text_capacity = frame->text_capacity * 2 + length + 4096;
        frame->text = reallocate(frame->text, frame->text_capacity);
    }

    memcpy(frame->text + frame->text_length, text, length);
    push(frame, (DrawItem){x, y, width, height, color, (uint32_t)frame->text_length, (uint32_t)length, false, ICON_NONE});
    frame->text_length += length;
}

void frame_icon(Frame *frame, float x, float y, float width, float height, uint32_t color, Icon icon) {
    frame_character(frame, x, y, width, height, color, icon.character, strlen(icon.character));
    frame->items[frame->count - 1].icon = (uint8_t)icon.font;
}

void frame_move(Frame *frame, size_t first, float x, float y) {
    for (size_t i = first; i < frame->count; i++) {
        frame->items[i].x += x;
        frame->items[i].y += y;
    }
}

void frame_bold(Frame *frame, size_t first) {
    for (size_t i = first; i < frame->count; i++) {
        frame->items[i].bold = true;
    }
}

void frame_clip(Frame *frame, size_t first, float width, float height) {
    size_t kept = first;

    for (size_t i = first; i < frame->count; i++) {
        DrawItem item = frame->items[i];
        float left = fmaxf(item.x, 0);
        float top = fmaxf(item.y, 0);
        float right = fminf(item.x + item.width, width);
        float bottom = fminf(item.y + item.height, height);
        bool whole = item.x >= 0 && item.y >= 0 && item.x + item.width <= width && item.y + item.height <= height;

        if (item.text_length == 0) {
            item.x = left;
            item.y = top;
            item.width = right - left;
            item.height = bottom - top;
        }

        if (item.text_length > 0 ? whole : right > left && bottom > top) {
            frame->items[kept++] = item;
        }
    }

    frame->count = kept;
}
