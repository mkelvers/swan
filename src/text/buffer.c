#include "buffer.h"

#include "allocate.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

// A piece tree. Text lives in blocks that are never changed once written, and a
// balanced tree lists the pieces of those blocks that make up the document.
// Nodes are shared between copies and duplicated only when an edit reaches one,
// which is what makes copies for undo and background saving nearly free.

// Finding a line scans at most one piece, so this bounds that scan. Tests set it
// very low to put piece boundaries everywhere.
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

// Places are at least `step` apart. When they run out, every other one goes and
// the step doubles, so they cover a line of any length evenly.
enum { PLACE_LIMIT = 64 };

typedef struct {
    size_t line_start;
    size_t step;
    size_t count;
    int tab_width;
    Place places[PLACE_LIMIT];
} Places;

struct Buffer {
    Node *root;
    Storage *storage;
    Places *places; // NULL until a line longer than a piece is walked.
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

// Trades one ownership of `node` for a node that is safe to change.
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

// Picking the root in proportion to size keeps the tree balanced on average, in
// any order of edits. This and split() both consume the nodes they are given.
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

// Finds the piece holding `offset` and where that piece begins.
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

// Steady typing lands here: the last piece written simply grows, so a paragraph
// is one piece rather than one per keystroke.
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

static Places *copy_places(const Places *places) {
    if (!places) {
        return NULL;
    }

    Places *copy = allocate(sizeof *copy);
    *copy = *places;

    return copy;
}

// A place depends on the text before it and on the one code point after it, which
// decides whether a new character begins there.
static void forget_places(Places *places, size_t edit_start) {
    enum { LONGEST_CODE_POINT = 4 };

    while (places && places->count > 0 && places->places[places->count - 1].offset + LONGEST_CODE_POINT > edit_start) {
        places->count--;
    }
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
    copy->places = copy_places(buffer->places);

    return copy;
}

void buffer_free(Buffer *buffer) {
    if (!buffer) {
        return;
    }

    release(buffer->root);
    release_storage(buffer->storage);
    free(buffer->places);
    free(buffer);
}

void buffer_restore(Buffer *buffer, const Buffer *source) {
    assert(buffer->storage == source->storage);
    Node *previous = buffer->root;
    Places *previous_places = buffer->places;
    buffer->root = retain(source->root);
    buffer->places = copy_places(source->places);
    release(previous);
    free(previous_places);
}

void buffer_replace(Buffer *buffer, size_t start, size_t end, const char *text, size_t length) {
    assert(start <= end && end <= buffer_length(buffer));
    forget_places(buffer->places, start);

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

void buffer_remember(const Buffer *buffer, size_t line_start, int tab_width, Place place) {
    if (place.offset - line_start < PIECE_LIMIT) {
        return;
    }

    Places *places = buffer->places;

    if (!places) {
        places = allocate(sizeof *places);
        places->count = 0;

        // Remembering changes nothing a caller can see, so it is allowed on a buffer
        // that is only being read.
        ((Buffer *)buffer)->places = places;
    }

    if (places->count == 0 || places->line_start != line_start || places->tab_width != tab_width) {
        places->line_start = line_start;
        places->tab_width = tab_width;
        places->step = PIECE_LIMIT;
        places->count = 0;
    }

    if (places->count == PLACE_LIMIT) {
        for (size_t i = 0; i < PLACE_LIMIT / 2; i++) {
            places->places[i] = places->places[i * 2 + 1];
        }

        places->count = PLACE_LIMIT / 2;
        places->step *= 2;
    }

    size_t last = places->count > 0 ? places->places[places->count - 1].offset : line_start;

    if (place.offset >= last + places->step) {
        places->places[places->count++] = place;
    }
}

Place buffer_recall(const Buffer *buffer, size_t line_start, int tab_width, size_t offset_limit, size_t column_limit) {
    const Places *places = buffer->places;

    if (places && places->line_start == line_start && places->tab_width == tab_width) {
        for (size_t i = places->count; i > 0; i--) {
            Place place = places->places[i - 1];

            if (place.offset <= offset_limit && place.column <= column_limit) {
                return place;
            }
        }
    }

    return (Place){line_start, 0};
}
