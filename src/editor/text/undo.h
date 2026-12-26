#pragma once

#include "buffer.h"

#include <stdint.h>

typedef struct {
    Buffer *text;
    size_t anchor;
    size_t head;
    uint64_t revision;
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
void history_record(History *history, Moment before);
bool history_undo(History *history, Moment now, Moment *out);
bool history_redo(History *history, Moment now, Moment *out);
void history_clear(History *history);
