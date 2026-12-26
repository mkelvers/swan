#include "positions.h"

#include "editor/text/allocate.h"
#include "editor/text/unicode.h"

#include <string.h>

typedef struct {
    size_t offset;
    size_t units;
} Reach;

static Reach walk(const Buffer *text, size_t start, size_t end, size_t unit_limit) {
    char part[4096];
    Reach reach = {start, 0};

    while (reach.offset < end && reach.units < unit_limit) {
        size_t wanted = end - reach.offset < sizeof part ? end - reach.offset : sizeof part;
        size_t length = buffer_read(text, reach.offset, wanted, part);
        bool last = reach.offset + length >= end;
        size_t i = 0;

        // A character may continue in the next part.
        while (i < length && (last || i + 4 <= length) && reach.units < unit_limit) {
            size_t size;
            size_t units = unicode_decode(part + i, length - i, &size) > 0xFFFF ? 2 : 1;

            if (reach.units + units > unit_limit) {
                reach.offset += i;
                return reach;
            }

            reach.units += units;
            i += size;
        }

        reach.offset += i;
    }

    return reach;
}

Position position_at(const Buffer *text, size_t offset) {
    size_t line = buffer_line_at(text, offset);

    return (Position){line, walk(text, buffer_line_start(text, line), offset, SIZE_MAX).units};
}

size_t position_offset(const Buffer *text, Position position) {
    if (position.line >= buffer_line_count(text)) {
        return buffer_length(text);
    }

    return walk(text, buffer_line_start(text, position.line), buffer_line_end(text, position.line), position.unit).offset;
}

char *position_text(const Buffer *text, size_t start, size_t end, size_t *length) {
    static const char replacement[] = "\xEF\xBF\xBD";
    size_t size = end - start;
    char *bytes = allocate(size);
    size = buffer_read(text, start, size, bytes);
    size_t damaged = 0;
    size_t step;

    for (size_t i = 0; i < size; i += step) {
        damaged += unicode_decode(bytes + i, size - i, &step) == REPLACEMENT_CHARACTER && step == 1;
    }

    *length = size + damaged * 2;

    if (damaged == 0) {
        return bytes;
    }

    char *repaired = allocate(*length);
    size_t written = 0;

    for (size_t i = 0; i < size; i += step) {
        bool valid = unicode_decode(bytes + i, size - i, &step) != REPLACEMENT_CHARACTER || step > 1;
        size_t count = valid ? step : sizeof replacement - 1;
        memcpy(repaired + written, valid ? bytes + i : replacement, count);
        written += count;
    }

    free(bytes);

    return repaired;
}
