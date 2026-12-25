#pragma once

#include "buffer.h"

#include <stdint.h>

// One state of the document to return to, with where the cursor was.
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

// Remembers `before`, the state just ahead of an edit, and forgets any redo.
// Takes ownership of `before.text`.
void history_record(History *history, Moment before);

// Steps back or forward. `now` is what the opposite step will return to. On
// success the caller owns `out->text`; otherwise it keeps ownership of `now.text`.
bool history_undo(History *history, Moment now, Moment *out);
bool history_redo(History *history, Moment now, Moment *out);

void history_clear(History *history);
