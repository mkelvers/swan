#pragma once

#include "buffer.h"

#include <stdint.h>

typedef struct {
    Buffer *text;
    size_t anchor;
    size_t head;
    uint64_t revision;
    const char *newline;
    int tab_width;
    bool indent_with_tabs;
} Moment;
typedef struct {
    Moment *moments;
    size_t count;
    size_t capacity;
} MomentStack;
typedef struct {
    MomentStack past;
    MomentStack future;
} History;
// Takes the text of the moment.
void history_record(History *history, Moment before);
// Undo and redo take the text of `now` and give the one of `out` to the caller, but only if they return true.
bool history_undo(History *history, Moment now, Moment *out);
bool history_redo(History *history, Moment now, Moment *out);
void history_clear(History *history);
