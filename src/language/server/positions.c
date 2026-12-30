#include "positions.h"

#include "editor/text/allocate.h"
#include "editor/text/unicode.h"

#include <string.h>

// Most code is ASCII, where every byte is one unit.
static size_t skip_ascii(const char *text, size_t length) {
    size_t skipped = 0;
    uint64_t bytes;

    for (; skipped + sizeof bytes <= length; skipped += sizeof bytes) {
        memcpy(&bytes, text + skipped, sizeof bytes);

        if (bytes & 0x8080808080808080) {
            break;
        }
    }

    return skipped;
}

static Place walk(const Buffer *text, size_t line, size_t end, size_t unit_limit) {
    char part[4096];
    size_t start = buffer_line_start(text, line);
    Place place = buffer_recall(text, start, UTF16_UNITS, end, unit_limit);
    size_t remember_from = place.offset + 1;

    while (place.offset < end && place.column < unit_limit) {
        size_t wanted = end - place.offset < sizeof part ? end - place.offset : sizeof part;
        size_t length = buffer_read(text, place.offset, wanted, part);
        bool last = place.offset + length >= end;
        size_t i = 0;

        // A character may continue in the next part.
        while (i < length && (last || i + 4 <= length) && place.column < unit_limit) {
            size_t units_left = unit_limit - place.column;
            size_t skipped = skip_ascii(part + i, units_left < length - i ? units_left : length - i);

            if (skipped > 0) {
                place.column += skipped;
                i += skipped;
                continue;
            }

            size_t size;
            size_t units = unicode_decode(part + i, length - i, &size) > 0xFFFF ? 2 : 1;

            if (place.column + units > unit_limit) {
                place.offset += i;
                return place;
            }

            place.column += units;
            i += size;
        }

        place.offset += i;

        // The end can be inside a character, which is no place to continue from.
        if (!last && place.offset >= remember_from) {
            remember_from = buffer_remember(text, start, UTF16_UNITS, place);
        }
    }

    return place;
}

Position position_at(const Buffer *text, size_t offset) {
    size_t line = buffer_line_at(text, offset);

    return (Position){line, walk(text, line, offset, SIZE_MAX).column};
}

size_t position_offset(const Buffer *text, Position position) {
    if (position.line >= buffer_line_count(text)) {
        return buffer_length(text);
    }

    return walk(text, position.line, buffer_line_end(text, position.line), position.unit).offset;
}

// Servers disagree on whether one without a line feed ends a line, and clangd counts it only in its answers.
static void replace_lone_returns(char *bytes, size_t length, char next) {
    for (char *at = bytes; (at = memchr(at, '\r', length - (size_t)(at - bytes))); at++) {
        char after = at + 1 < bytes + length ? at[1] : next;
        *at = after == '\n' ? '\r' : ' ';
    }
}

char *position_text(const Buffer *text, size_t start, size_t end, size_t *length) {
    size_t size = end - start;
    char *bytes = allocate(size + 1);
    bytes[size] = 0;
    *length = buffer_read(text, start, size + 1, bytes);
    *length = *length < size ? *length : size;
    replace_lone_returns(bytes, *length, bytes[size]);
    char *repaired = unicode_repair(bytes, *length, length);

    if (!repaired) {
        return bytes;
    }

    free(bytes);

    return repaired;
}
