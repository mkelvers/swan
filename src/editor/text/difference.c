#include "allocate.h"
#include "buffer.h"
#include "pieces.h"
#include "unicode.h"

#include <string.h>

typedef struct {
    const Node *node;
    bool alone;
} Step;

typedef struct {
    Step *steps;
    size_t count;
    size_t capacity;
    size_t used;
    bool backwards;
} Walk;

static void push(Walk *walk, const Node *node, bool alone) {
    if (!node) {
        return;
    }

    if (walk->count == walk->capacity) {
        walk->capacity = walk->capacity ? walk->capacity * 2 : 64;
        walk->steps = reallocate(walk->steps, walk->capacity * sizeof *walk->steps);
    }

    walk->steps[walk->count++] = (Step){node, alone};
}

static void open_top(Walk *walk) {
    const Node *node = walk->steps[--walk->count].node;
    push(walk, walk->backwards ? node->left : node->right, false);
    push(walk, node, true);
    push(walk, walk->backwards ? node->right : node->left, false);
}

static const char *upcoming(const Walk *walk, const Node *piece, size_t length) {
    return walk->backwards ? piece->text + piece->length - walk->used - length : piece->text + walk->used;
}

static void consume(Walk *walk, const Node *piece, size_t length) {
    walk->used += length;

    if (walk->used == piece->length) {
        walk->used = 0;
        walk->count--;
    }
}

static size_t count_same(const char *a, const char *b, size_t length, bool backwards) {
    if (a == b || memcmp(a, b, length) == 0) {
        return length;
    }

    size_t same = 0;

    while (backwards ? a[length - 1 - same] == b[length - 1 - same] : a[same] == b[same]) {
        same++;
    }

    return same;
}

static size_t shared_length(const Node *before, const Node *after, bool backwards) {
    Walk a = {.backwards = backwards};
    Walk b = {.backwards = backwards};
    push(&a, before, false);
    push(&b, after, false);
    size_t shared = 0;

    while (a.count > 0 && b.count > 0) {
        Step x = a.steps[a.count - 1];
        Step y = b.steps[b.count - 1];

        if (!x.alone && !y.alone && x.node == y.node) {
            shared += x.node->total_length;
            a.count--;
            b.count--;
        } else if (!x.alone && (y.alone || x.node->total_length >= y.node->total_length)) {
            // Opening the larger one first always brings a shared part to the top of both.
            open_top(&a);
        } else if (!y.alone) {
            open_top(&b);
        } else {
            size_t x_left = x.node->length - a.used;
            size_t y_left = y.node->length - b.used;
            size_t length = x_left < y_left ? x_left : y_left;
            size_t same = count_same(upcoming(&a, x.node, length), upcoming(&b, y.node, length), length, backwards);
            shared += same;

            if (same < length) {
                break;
            }

            consume(&a, x.node, length);
            consume(&b, y.node, length);
        }
    }

    free(a.steps);
    free(b.steps);

    return shared;
}

typedef struct {
    size_t start;
    size_t end;
} Span;

// The character that the offset is in the middle of. If it isn't in one, the span is empty.
static Span character_around(const Buffer *buffer, size_t offset) {
    char bytes[8];
    size_t first = offset < 3 ? 0 : offset - 3;
    size_t length = buffer_read(buffer, first, offset - first + 3, bytes);

    for (size_t i = first; i < offset; i++) {
        size_t size;
        unicode_decode(bytes + (i - first), length - (i - first), &size);

        if (i + size > offset) {
            return (Span){i, i + size};
        }
    }

    return (Span){offset, offset};
}

// Covers every difference with one change, widened so that it never splits a character.
bool buffer_difference(const Buffer *before, const Buffer *after, Change *change) {
    size_t old_length = buffer_length(before);
    size_t new_length = buffer_length(after);
    size_t shorter = old_length < new_length ? old_length : new_length;
    size_t start = before->root == after->root ? old_length : shared_length(before->root, after->root, false);

    if (start == old_length && start == new_length) {
        return false;
    }

    size_t tail = shared_length(before->root, after->root, true);
    tail = tail < shorter - start ? tail : shorter - start;

    start = character_around(before, start).start;
    start = character_around(after, start).start;
    tail = old_length - character_around(before, old_length - tail).end;
    tail = new_length - character_around(after, new_length - tail).end;

    *change = (Change){start, old_length - tail, new_length - tail};

    return true;
}
