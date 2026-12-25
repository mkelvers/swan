#include "buffer.h"

#include "allocate.h"
#include "unicode.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>


#ifndef PIECE_LIMIT
#define PIECE_LIMIT ((size_t)16 * 1024)
#endif

typedef struct Node {
    struct Node *left;
    struct Node *right;
    const char *text;
    size_t total_length;
    size_t total_newlines;
    uint32_t length;
    uint32_t newlines;
    uint32_t pieces;
    uint32_t owners;
} Node;

typedef struct {
    char **blocks;
    size_t block_count;
    size_t block_capacity;
    char *tail;
    size_t tail_space;
    uint32_t owners;
} Storage;

struct Buffer {
    Node *root;
    Storage *storage;
    Places *places;
};

static uint32_t count_newlines(const char *text, size_t length) {
    uint32_t count = 0;

    for (size_t i = 0; i < length; i++) {
        count += text[i] == '\n';
    }

    return count;
}

static void add_block(Storage *storage, char *block) {
    if (storage->block_count == storage->block_capacity) {
        storage->block_capacity = storage->block_capacity ? storage->block_capacity * 2 : 4;
        storage->blocks = reallocate(storage->blocks, storage->block_capacity * sizeof *storage->blocks);
    }

    storage->blocks[storage->block_count++] = block;
}

static void release_storage(Storage *storage) {
    if (--storage->owners > 0) {
        return;
    }

    for (size_t i = 0; i < storage->block_count; i++) {
        free(storage->blocks[i]);
    }

    free(storage->blocks);
    free(storage);
}

static size_t length_of(const Node *node) {
    return node ? node->total_length : 0;
}

static size_t newlines_of(const Node *node) {
    return node ? node->total_newlines : 0;
}

static uint32_t pieces_of(const Node *node) {
    return node ? node->pieces : 0;
}

static void update(Node *node) {
    node->total_length = length_of(node->left) + node->length + length_of(node->right);
    node->total_newlines = newlines_of(node->left) + node->newlines + newlines_of(node->right);
    node->pieces = pieces_of(node->left) + 1 + pieces_of(node->right);
}

static Node *retain(Node *node) {
    if (node) {
        node->owners++;
    }

    return node;
}

static void release(Node *node) {
    if (!node || --node->owners > 0) {
        return;
    }

    release(node->left);
    release(node->right);
    free(node);
}

static Node *new_node(const char *text, size_t length, uint32_t newlines) {
    Node *node = allocate(sizeof *node);
    *node = (Node){.text = text, .length = (uint32_t)length, .newlines = newlines, .owners = 1};
    update(node);

    return node;
}

static Node *own(Node *node) {
    if (node->owners == 1) {
        return node;
    }

    Node *copy = allocate(sizeof *copy);
    *copy = *node;
    copy->owners = 1;
    retain(copy->left);
    retain(copy->right);
    node->owners--;

    return copy;
}

static uint32_t next_random(void) {
    static uint32_t state = 2463534242u;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;

    return state;
}

static Node *merge(Node *left, Node *right) {
    if (!left) {
        return right;
    }

    if (!right) {
        return left;
    }

    uint32_t total = left->pieces + right->pieces;

    if (next_random() % total < left->pieces) {
        left = own(left);
        left->right = merge(left->right, right);
        update(left);
        return left;
    }

    right = own(right);
    right->left = merge(left, right->left);
    update(right);

    return right;
}

static void split(Node *node, size_t offset, Node **left, Node **right) {
    if (!node) {
        *left = NULL;
        *right = NULL;
        return;
    }

    node = own(node);
    size_t before = length_of(node->left);

    if (offset <= before) {
        split(node->left, offset, left, &node->left);
        update(node);
        *right = node;
        return;
    }

    if (offset >= before + node->length) {
        split(node->right, offset - before - node->length, &node->right, right);
        update(node);
        *left = node;
        return;
    }

    size_t kept = offset - before;
    size_t moved = node->length - kept;
    uint32_t moved_newlines;

    if (moved < kept) {
        moved_newlines = count_newlines(node->text + kept, moved);
    } else {
        moved_newlines = node->newlines - count_newlines(node->text, kept);
    }

    *right = merge(new_node(node->text + kept, moved, moved_newlines), node->right);
    node->right = NULL;
    node->length = (uint32_t)kept;
    node->newlines -= moved_newlines;
    update(node);
    *left = node;
}

static Node *build(const char *text, size_t length) {
    if (length == 0) {
        return NULL;
    }

    size_t pieces = (length + PIECE_LIMIT - 1) / PIECE_LIMIT;
    size_t start = pieces / 2 * PIECE_LIMIT;
    size_t piece = length - start < PIECE_LIMIT ? length - start : PIECE_LIMIT;

    Node *node = new_node(text + start, piece, count_newlines(text + start, piece));
    node->left = build(text, start);
    node->right = build(text + start + piece, length - start - piece);
    update(node);

    return node;
}

static const Node *find(const Node *node, size_t offset, size_t *piece_start) {
    size_t base = 0;

    while (node) {
        size_t before = length_of(node->left);

        if (offset < base + before) {
            node = node->left;
        } else if (offset < base + before + node->length) {
            *piece_start = base + before;
            return node;
        } else {
            base += before + node->length;
            node = node->right;
        }
    }

    return NULL;
}

static bool extend(Buffer *buffer, size_t offset, const char *text, size_t length) {
    Storage *storage = buffer->storage;
    size_t piece_start;
    const Node *piece = offset > 0 ? find(buffer->root, offset - 1, &piece_start) : NULL;

    if (!piece || length > storage->tail_space) {
        return false;
    }

    bool at_tail = piece_start + piece->length == offset && piece->text + piece->length == storage->tail;

    if (!at_tail) {
        return false;
    }

    memcpy(storage->tail, text, length);
    storage->tail += length;
    storage->tail_space -= length;

    uint32_t newlines = count_newlines(text, length);
    Node **link = &buffer->root;

    for (;;) {
        Node *node = own(*link);
        *link = node;
        node->total_length += length;
        node->total_newlines += newlines;
        size_t before = length_of(node->left);

        if (offset <= before) {
            link = &node->left;
        } else if (offset > before + node->length) {
            offset -= before + node->length;
            link = &node->right;
        } else {
            node->length += (uint32_t)length;
            node->newlines += newlines;
            return true;
        }
    }
}

static Node *write_pieces(Storage *storage, const char *text, size_t length) {
    Node *pieces = NULL;

    while (length > 0) {
        if (storage->tail_space == 0) {
            storage->tail = allocate(PIECE_LIMIT);
            storage->tail_space = PIECE_LIMIT;
            add_block(storage, storage->tail);
        }

        size_t written = length < storage->tail_space ? length : storage->tail_space;
        memcpy(storage->tail, text, written);
        pieces = merge(pieces, new_node(storage->tail, written, count_newlines(text, written)));
        storage->tail += written;
        storage->tail_space -= written;
        text += written;
        length -= written;
    }

    return pieces;
}

Buffer *buffer_new(char *bytes, size_t length) {
    Buffer *buffer = allocate(sizeof *buffer);
    buffer->places = NULL;
    buffer->storage = allocate(sizeof *buffer->storage);
    *buffer->storage = (Storage){.owners = 1};
    buffer->root = build(bytes, length);

    if (bytes) {
        add_block(buffer->storage, bytes);
    }

    return buffer;
}

Buffer *buffer_copy(const Buffer *buffer) {
    Buffer *copy = allocate(sizeof *copy);
    copy->root = retain(buffer->root);
    copy->storage = buffer->storage;
    copy->storage->owners++;
    copy->places = buffer->places ? places_copy(buffer->places) : NULL;

    return copy;
}

void buffer_free(Buffer *buffer) {
    if (!buffer) {
        return;
    }

    release(buffer->root);
    release_storage(buffer->storage);

    if (buffer->places) {
        places_free(buffer->places);
    }

    free(buffer);
}

void buffer_restore(Buffer *buffer, const Buffer *source) {
    assert(buffer->storage == source->storage);
    Node *previous = buffer->root;
    Places *previous_places = buffer->places;
    buffer->root = retain(source->root);
    buffer->places = source->places ? places_copy(source->places) : NULL;
    release(previous);

    if (previous_places) {
        places_free(previous_places);
    }
}

void buffer_replace(Buffer *buffer, size_t start, size_t end, const char *text, size_t length) {
    assert(start <= end && end <= buffer_length(buffer));

    if (buffer->places) {
        places_edit(buffer->places, start, end, length);
    }

    if (start == end && (length == 0 || extend(buffer, start, text, length))) {
        return;
    }

    Node *left;
    Node *removed;
    Node *right;
    split(buffer->root, start, &left, &right);
    split(right, end - start, &removed, &right);
    release(removed);

    Node *added = write_pieces(buffer->storage, text, length);
    buffer->root = merge(merge(left, added), right);
}

size_t buffer_length(const Buffer *buffer) {
    return length_of(buffer->root);
}

const char *buffer_chunk(const Buffer *buffer, size_t offset, size_t *length) {
    size_t piece_start;
    const Node *piece = find(buffer->root, offset, &piece_start);

    if (!piece) {
        *length = 0;
        return NULL;
    }

    size_t skipped = offset - piece_start;
    *length = piece->length - skipped;

    return piece->text + skipped;
}

size_t buffer_read(const Buffer *buffer, size_t offset, size_t length, char *out) {
    size_t copied = 0;

    while (copied < length) {
        size_t available;
        const char *chunk = buffer_chunk(buffer, offset + copied, &available);

        if (!chunk) {
            break;
        }

        size_t wanted = length - copied;
        size_t taken = wanted < available ? wanted : available;
        memcpy(out + copied, chunk, taken);
        copied += taken;
    }

    return copied;
}

size_t buffer_line_count(const Buffer *buffer) {
    return newlines_of(buffer->root) + 1;
}

size_t buffer_line_at(const Buffer *buffer, size_t offset) {
    const Node *node = buffer->root;
    size_t line = 0;

    while (node) {
        size_t before = length_of(node->left);

        if (offset <= before) {
            node = node->left;
            continue;
        }

        line += newlines_of(node->left);
        offset -= before;

        if (offset <= node->length) {
            return line + count_newlines(node->text, offset);
        }

        line += node->newlines;
        offset -= node->length;
        node = node->right;
    }

    return line;
}

size_t buffer_line_start(const Buffer *buffer, size_t line) {
    assert(line < buffer_line_count(buffer));

    if (line == 0) {
        return 0;
    }

    const Node *node = buffer->root;
    size_t start = 0;

    // The line begins right after the newline numbered `line`, counting from one.
    for (;;) {
        size_t before = newlines_of(node->left);

        if (line <= before) {
            node = node->left;
            continue;
        }

        line -= before;
        start += length_of(node->left);

        if (line > node->newlines) {
            line -= node->newlines;
            start += node->length;
            node = node->right;
            continue;
        }

        const char *cursor = node->text;

        for (; line > 0; line--) {
            cursor = memchr(cursor, '\n', (size_t)(node->text + node->length - cursor));
            cursor++;
        }

        return start + (size_t)(cursor - node->text);
    }
}

size_t buffer_line_end(const Buffer *buffer, size_t line) {
    if (line + 1 >= buffer_line_count(buffer)) {
        return buffer_length(buffer);
    }

    size_t end = buffer_line_start(buffer, line + 1) - 1;
    char previous;
    bool carriage_return = end > buffer_line_start(buffer, line) && buffer_read(buffer, end - 1, 1, &previous) &&
                           previous == '\r';

    return carriage_return ? end - 1 : end;
}

size_t buffer_remember(const Buffer *buffer, size_t line_start, int tab_width, Place place) {
    if (place.offset - line_start >= PIECE_LIMIT) {
        if (!buffer->places) {
            // Remembering changes nothing a caller can see, so it is allowed on a
            // buffer that is only being read.
            ((Buffer *)buffer)->places = places_new();
        }

        places_add(buffer->places, line_start, tab_width, PIECE_LIMIT, place);
    }

    return place.offset + PIECE_LIMIT;
}

Place buffer_recall(const Buffer *buffer, size_t line_start, int tab_width, size_t offset_limit, size_t column_limit) {
    if (!buffer->places) {
        return (Place){line_start, 0};
    }

    return places_find(buffer->places, line_start, tab_width, offset_limit, column_limit);
}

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
