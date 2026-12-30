#include "buffer.h"

#include "allocate.h"
#include "pieces.h"

#include <assert.h>
#include <string.h>

// Walking that far takes no time that anyone could notice, even through a screen of lines that aren't ASCII.
#define PLACE_GAP (PIECE_LIMIT / 16)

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

static bool extend(Buffer *buffer, size_t offset, const char *text, size_t length) {
    Storage *storage = buffer->storage;
    size_t piece_start;
    const Node *piece = offset > 0 ? find_piece(buffer->root, offset - 1, &piece_start) : NULL;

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
        Node *node = own_piece(*link);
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
        pieces = merge_pieces(pieces, new_piece(storage->tail, written, count_newlines(text, written)));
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
    buffer->version = 0;
    buffer->storage = allocate(sizeof *buffer->storage);
    *buffer->storage = (Storage){.owners = 1};
    buffer->root = build_pieces(bytes, length);

    if (bytes) {
        add_block(buffer->storage, bytes);
    }

    return buffer;
}

Buffer *buffer_copy(const Buffer *buffer) {
    Buffer *copy = allocate(sizeof *copy);
    copy->root = retain_pieces(buffer->root);
    copy->storage = buffer->storage;
    copy->storage->owners++;
    copy->places = buffer->places ? places_copy(buffer->places) : NULL;
    copy->version = buffer->version;

    return copy;
}

void buffer_free(Buffer *buffer) {
    if (!buffer) {
        return;
    }

    release_pieces(buffer->root);
    release_storage(buffer->storage);

    if (buffer->places) {
        places_free(buffer->places);
    }

    free(buffer);
}

void buffer_restore(Buffer *buffer, const Buffer *source) {
    Change change;

    if ((buffer->places || source->places) && buffer_difference(buffer, source, &change)) {
        if (!buffer->places) {
            buffer->places = places_new();
        }

        places_edit(buffer->places, change.start, change.old_end, change.new_end - change.start);

        if (source->places) {
            places_restore(buffer->places, source->places, change.start, change.new_end, PLACE_GAP);
        }
    }

    Buffer previous = *buffer;
    source->storage->owners++;
    buffer->root = retain_pieces(source->root);
    buffer->storage = source->storage;
    buffer->version = source->version;
    release_pieces(previous.root);
    release_storage(previous.storage);
}

void buffer_replace(Buffer *buffer, size_t start, size_t end, const char *text, size_t length) {
    assert(start <= end && end <= buffer_length(buffer));
    buffer->version = ++buffer->storage->versions;

    if (buffer->places) {
        places_edit(buffer->places, start, end, length);
    }

    if (start == end && (length == 0 || extend(buffer, start, text, length))) {
        return;
    }

    Node *left;
    Node *removed;
    Node *right;
    split_pieces(buffer->root, start, &left, &right);
    split_pieces(right, end - start, &removed, &right);
    release_pieces(removed);

    Node *added = write_pieces(buffer->storage, text, length);
    buffer->root = merge_pieces(merge_pieces(left, added), right);
}

uint64_t buffer_version(const Buffer *buffer) {
    return buffer->version;
}

size_t buffer_length(const Buffer *buffer) {
    return length_of(buffer->root);
}

const char *buffer_chunk(const Buffer *buffer, size_t offset, size_t *length) {
    size_t piece_start;
    const Node *piece = find_piece(buffer->root, offset, &piece_start);

    if (!piece) {
        *length = 0;
        return NULL;
    }

    size_t skipped = offset - piece_start;
    *length = piece->length - skipped;

    return piece->text + skipped;
}

const char *buffer_chunk_before(const Buffer *buffer, size_t offset, size_t *length) {
    size_t piece_start;
    const Node *piece = offset > 0 ? find_piece(buffer->root, offset - 1, &piece_start) : NULL;
    *length = piece ? offset - piece_start : 0;

    return piece ? piece->text : NULL;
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
        size_t remaining = node->length;

        // Counting a block at once is cheaper than finding hundreds of newlines one by one.
        while (line > 32) {
            size_t half = remaining / 2;
            size_t lines = count_newlines(cursor, half);

            if (lines < line) {
                line -= lines;
                cursor += half;
                remaining -= half;
            } else {
                remaining = half;
            }
        }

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
    bool carriage_return = end > 0 && buffer_read(buffer, end - 1, 1, &previous) &&
                           previous == '\r';

    return carriage_return ? end - 1 : end;
}

size_t buffer_remember(const Buffer *buffer, size_t line_start, int tab_width, Place place) {
    if (place.offset - line_start >= PLACE_GAP) {
        if (!buffer->places) {
            // Remembering changes nothing a caller can see, so it is allowed on a
            // buffer that is only being read.
            ((Buffer *)buffer)->places = places_new();
        }

        places_add(buffer->places, line_start, tab_width, PLACE_GAP, place);
    }

    return place.offset + PLACE_GAP;
}

Place buffer_recall(const Buffer *buffer, size_t line_start, int tab_width, size_t offset_limit, size_t column_limit) {
    if (!buffer->places) {
        return (Place){line_start, 0};
    }

    return places_find(buffer->places, line_start, tab_width, offset_limit, column_limit);
}
