#include "walk.h"

#include "unicode.h"

#include <string.h>

typedef enum {
    KIND_SPACE,
    KIND_NEWLINE,
    KIND_PUNCTUATION,
    KIND_WORD,
} Kind;

// Without branches, so that the compiler can compare many bytes at once.
static bool is_plain(char byte) {
    return (byte >= 0x20) & (byte < 0x7F);
}

size_t walk_cluster(const Buffer *buffer, size_t offset, char *out) {
    size_t available;
    const char *chunk = buffer_chunk(buffer, offset, &available);

    if (!chunk) {
        return 0;
    }

    // Nothing can join two plain characters, so most text needs no table lookup.
    if (available > 1 && is_plain(chunk[0]) && is_plain(chunk[1])) {
        out[0] = chunk[0];
        return 1;
    }

    size_t length = buffer_read(buffer, offset, CLUSTER_LIMIT, out);

    return unicode_cluster(out, length);
}

size_t walk_next(const Buffer *buffer, size_t offset) {
    char cluster[CLUSTER_LIMIT];

    return offset + walk_cluster(buffer, offset, cluster);
}

// Clusters can only be told apart going forward, but between some characters every walk stops, wherever it started.
static bool always_stops(const Buffer *buffer, size_t from, size_t offset) {
    char text[8];
    size_t start = offset - from > 4 ? offset - 4 : from;
    size_t middle = offset - start;
    size_t length = buffer_read(buffer, start, middle + 4, text);

    if (middle == 0 || length == middle) {
        return true;
    }

    if (((unsigned char)text[middle] & 0xC0) == 0x80) {
        return false;
    }

    if (is_plain(text[middle - 1]) && is_plain(text[middle])) {
        return true;
    }

    size_t before = middle - 1;

    while (before > 0 && ((unsigned char)text[before] & 0xC0) == 0x80) {
        before--;
    }

    size_t size;
    size_t next_size;
    uint32_t point = unicode_decode(text + before, middle - before, &size);

    return before + size == middle &&
           unicode_breaks(point, unicode_decode(text + middle, length - middle, &next_size));
}

// The last one up to the offset, or else `from`.
static size_t safe_stop_before(const Buffer *buffer, size_t from, size_t offset) {
    while (offset > from && !always_stops(buffer, from, offset)) {
        offset--;
    }

    return offset;
}

static size_t safe_stop_after(const Buffer *buffer, size_t offset, size_t to) {
    while (offset < to && !always_stops(buffer, offset < 4 ? 0 : offset - 4, offset)) {
        offset++;
    }

    return offset;
}

size_t walk_previous(const Buffer *buffer, size_t offset) {
    if (offset == 0) {
        return 0;
    }

    size_t line_start = buffer_line_start(buffer, buffer_line_at(buffer, offset - 1));
    size_t start = offset - line_start > CLUSTER_LIMIT * 4 ? offset - CLUSTER_LIMIT * 4 : line_start;
    start = safe_stop_before(buffer, start, offset - 1);
    char byte;

    while (start < offset && buffer_read(buffer, start, 1, &byte) && ((unsigned char)byte & 0xC0) == 0x80) {
        start++;
    }

    if (start == offset) {
        return offset - 1;
    }

    for (;;) {
        size_t next = walk_next(buffer, start);

        if (next >= offset) {
            return start;
        }

        start = next;
    }
}

// Without branches, so that the compiler can compare many bytes at once.
static Kind kind_of(char character) {
    unsigned char byte = (unsigned char)character;
    unsigned char lower = byte | 0x20;
    bool newline = (byte == '\n') | (byte == '\r');
    bool space = (byte == ' ') | (byte == '\t');
    bool name = ((lower >= 'a') & (lower <= 'z')) | ((byte >= '0') & (byte <= '9')) | (byte == '_');
    bool punctuation = (byte > ' ') & (byte < 0x7F) & !name;
    Kind kind = punctuation ? KIND_PUNCTUATION : KIND_WORD;
    kind = space ? KIND_SPACE : kind;

    return newline ? KIND_NEWLINE : kind;
}

static Kind kind_at(const Buffer *buffer, size_t offset) {
    char byte = '\n';
    buffer_read(buffer, offset, 1, &byte);

    return kind_of(byte);
}

bool walk_is_word(const Buffer *buffer, size_t offset) {
    return kind_at(buffer, offset) == KIND_WORD;
}

static size_t count_kind(const char *text, size_t length, Kind kind, bool backwards) {
    enum { BLOCK = 64 };
    size_t count = 0;

    while (length - count >= BLOCK) {
        const char *block = backwards ? text + length - count - BLOCK : text + count;
        unsigned char other = 0;

        for (size_t i = 0; i < BLOCK; i++) {
            other |= kind_of(block[i]) != kind;
        }

        if (other) {
            break;
        }

        count += BLOCK;
    }

    while (count < length && kind_of(backwards ? text[length - count - 1] : text[count]) == kind) {
        count++;
    }

    return count;
}

// A cluster is of the kind of its first byte, but the rest of it can look like another kind. So these go over the bytes of
// a kind at once, and then over the clusters where they end.
static size_t run_start(const Buffer *buffer, size_t offset, Kind kind) {
    size_t counted = offset;

    while (offset > 0) {
        if (offset <= counted) {
            size_t available;
            size_t count;
            counted = offset;

            do {
                const char *chunk = buffer_chunk_before(buffer, counted, &available);
                count = count_kind(chunk, available, kind, true);
                counted -= count;
            } while (counted > 0 && count == available);

            offset = safe_stop_after(buffer, counted, offset);

            if (offset == 0) {
                break;
            }
        }

        size_t previous = walk_previous(buffer, offset);

        if (kind_at(buffer, previous) != kind) {
            break;
        }

        offset = previous;
    }

    return offset;
}

static size_t run_end(const Buffer *buffer, size_t offset, Kind kind) {
    size_t length = buffer_length(buffer);

    while (offset < length && kind_at(buffer, offset) == kind) {
        size_t available;
        size_t count;
        size_t counted = offset;

        do {
            const char *chunk = buffer_chunk(buffer, counted, &available);
            count = count_kind(chunk, available, kind, false);
            counted += count;
        } while (counted < length && count == available);

        // One byte is walked over as quickly as it is checked.
        if (counted - offset > 1) {
            offset = safe_stop_before(buffer, offset, counted);
        }

        while (offset < counted) {
            offset = walk_next(buffer, offset);
        }
    }

    return offset;
}

void walk_word(const Buffer *buffer, size_t offset, size_t *start, size_t *end) {
    size_t line_start = buffer_line_start(buffer, buffer_line_at(buffer, offset));
    bool line_over = offset == buffer_length(buffer) || kind_at(buffer, offset) == KIND_NEWLINE;

    if (line_over && offset == line_start) {
        *start = offset;
        *end = offset;
        return;
    }

    Kind kind = kind_at(buffer, line_over ? walk_previous(buffer, offset) : offset);

    // Clicking just after a word means the word, not the gap that follows it.
    if (!line_over && kind != KIND_WORD && offset > line_start) {
        Kind before = kind_at(buffer, walk_previous(buffer, offset));
        kind = before == KIND_WORD ? before : kind;
    }

    *start = run_start(buffer, offset, kind);
    *end = run_end(buffer, offset, kind);
}

size_t walk_word_start(const Buffer *buffer, size_t offset) {
    return run_start(buffer, offset, KIND_WORD);
}

size_t walk_word_left(const Buffer *buffer, size_t offset) {
    offset = run_start(buffer, offset, KIND_SPACE);

    if (offset == 0) {
        return 0;
    }

    size_t previous = walk_previous(buffer, offset);
    Kind kind = kind_at(buffer, previous);

    return kind == KIND_NEWLINE ? previous : run_start(buffer, offset, kind);
}

size_t walk_word_right(const Buffer *buffer, size_t offset) {
    offset = run_end(buffer, offset, KIND_SPACE);

    if (offset == buffer_length(buffer)) {
        return offset;
    }

    Kind kind = kind_at(buffer, offset);

    return kind == KIND_NEWLINE ? walk_next(buffer, offset) : run_end(buffer, offset, kind);
}

size_t walk_columns(const char *cluster, size_t length, size_t column, int tab_width) {
    if (cluster[0] == '\t') {
        size_t width = (size_t)tab_width;

        return width - column % width;
    }

    return (size_t)unicode_width(cluster, length);
}

static size_t count_plain(const char *text, size_t length) {
    enum { BLOCK = 64 };
    size_t count = 0;

    for (; length - count >= BLOCK; count += BLOCK) {
        unsigned char other = 0;

        for (size_t i = 0; i < BLOCK; i++) {
            other |= !is_plain(text[count + i]);
        }

        if (other) {
            break;
        }
    }

    while (count < length && is_plain(text[count])) {
        count++;
    }

    return count;
}

static Place walk_line(const Buffer *buffer, size_t line, size_t offset_limit, size_t column_limit, int tab_width) {
    size_t start = buffer_line_start(buffer, line);
    size_t end = buffer_line_end(buffer, line);
    end = offset_limit < end ? offset_limit : end;
    Place place = buffer_recall(buffer, start, tab_width, end, column_limit);
    size_t remember_from = place.offset + 1;
    bool alone = true;

    while (place.offset < end) {
        size_t available;
        const char *chunk = buffer_chunk(buffer, place.offset, &available);
        size_t room = end - place.offset < available ? end - place.offset : available;
        // Only a tab has more columns than bytes.
        size_t columns_left = column_limit - place.column;
        room = columns_left < room ? columns_left : room;
        size_t plain = count_plain(chunk, room);

        // The last one may join with what follows, so leave it to the slow path.
        if (plain > 1) {
            place.offset += plain - 1;
            place.column += plain - 1;
        } else if (room > 1 && alone && (unsigned char)chunk[0] >= 0x20) {
            // Not further than the next place to remember, as this isn't as fast as plain text.
            size_t limit = remember_from - place.offset;
            size_t columns;
            place.offset += unicode_simple(chunk, available, limit < room ? limit : room, &columns);
            place.column += columns;
        }

        char cluster[CLUSTER_LIMIT];
        size_t size = walk_cluster(buffer, place.offset, cluster);
        size_t columns = walk_columns(cluster, size, place.column, tab_width);

        if (place.offset + size > end || place.column + columns > column_limit) {
            break;
        }

        place.offset += size;
        place.column += columns;
        // Where characters join or tabs stand between them, looking for a run of others would be in vain each time.
        size_t first;
        unicode_decode(cluster, size, &first);
        alone = first == size && cluster[0] != '\t';

        if (place.offset >= remember_from) {
            remember_from = buffer_remember(buffer, start, tab_width, place);
        }
    }

    return place;
}

Place walk_to_offset(const Buffer *buffer, size_t line, size_t offset, int tab_width) {
    return walk_line(buffer, line, offset, SIZE_MAX, tab_width);
}

Place walk_to_column(const Buffer *buffer, size_t line, size_t column, int tab_width) {
    return walk_line(buffer, line, SIZE_MAX, column, tab_width);
}
