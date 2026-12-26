#include "undo.h"

#include "allocate.h"

static void push(MomentStack *stack, Moment moment) {
    if (stack->count == stack->capacity) {
        stack->capacity = stack->capacity ? stack->capacity * 2 : 32;
        stack->moments = reallocate(stack->moments, stack->capacity * sizeof *stack->moments);
    }

    stack->moments[stack->count++] = moment;
}

static void clear(MomentStack *stack) {
    for (size_t i = 0; i < stack->count; i++) {
        buffer_free(stack->moments[i].text);
    }

    free(stack->moments);
    *stack = (MomentStack){0};
}

static bool step(MomentStack *from, MomentStack *to, Moment now, Moment *out) {
    if (from->count == 0) {
        return false;
    }

    *out = from->moments[--from->count];
    push(to, now);

    return true;
}

void history_record(History *history, Moment before) {
    clear(&history->future);
    push(&history->past, before);
}

bool history_undo(History *history, Moment now, Moment *out) {
    return step(&history->past, &history->future, now, out);
}

bool history_redo(History *history, Moment now, Moment *out) {
    return step(&history->future, &history->past, now, out);
}

void history_clear(History *history) {
    clear(&history->past);
    clear(&history->future);
}
