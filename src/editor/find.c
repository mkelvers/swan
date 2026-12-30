#include "find.h"

#include "editor/text/unicode.h"

#include <string.h>

// `text` holds the first `available` bytes at `offset`.
static bool matches_at(const Buffer *buffer, size_t offset, const char *text, size_t available, const char *query,
                       size_t length, size_t *end) {
    size_t position = 0;

    while (position < length) {
        char bytes[4];

        // Reading the buffer is slow, so it is only for characters that a piece may cut.
        if (available < sizeof bytes) {
            available = buffer_read(buffer, offset, sizeof bytes, bytes);
            text = bytes;
        }

        if (available == 0) {
            return false;
        }

        size_t query_size;
        size_t text_size;
        uint32_t wanted = unicode_decode(query + position, length - position, &query_size);
        uint32_t found = unicode_decode(text, available, &text_size);

        if (wanted != found && unicode_fold(wanted) != unicode_fold(found)) {
            return false;
        }

        position += query_size;
        offset += text_size;
        text += text_size;
        available -= text_size;
    }

    *end = offset;

    return true;
}

static const char *search_byte(const char *from, const char *end, char byte) {
    const char *found = from < end ? memchr(from, byte, (size_t)(end - from)) : NULL;

    return found ? found : end;
}

bool find_first(const Buffer *buffer, const char *query, size_t length, size_t from, size_t limit, Match *match) {
    if (length == 0) {
        return false;
    }

    // Letters outside ASCII can differ in their first byte between cases, so those
    // are tried at every character. So are k and s, which the Kelvin sign and the
    // long s match. The rest jump between likely places.
    char lower = (char)unicode_fold((unsigned char)query[0]);
    bool plain = (unsigned char)query[0] < 0x80 && lower != 'k' && lower != 's';
    char upper = lower >= 'a' && lower <= 'z' ? (char)(lower - 32) : lower;

    while (from < limit) {
        size_t available;
        const char *chunk = buffer_chunk(buffer, from, &available);

        if (!chunk) {
            return false;
        }

        const char *end = chunk + (limit - from < available ? limit - from : available);
        const char *next_lower = plain ? search_byte(chunk, end, lower) : chunk;
        const char *next_upper = plain ? search_byte(chunk, end, upper) : chunk;

        for (const char *cursor = chunk; cursor < end;) {
            if (plain) {
                next_lower = next_lower < cursor ? search_byte(cursor, end, lower) : next_lower;
                next_upper = next_upper < cursor ? search_byte(cursor, end, upper) : next_upper;
                cursor = next_lower < next_upper ? next_lower : next_upper;
            }

            if (cursor == end) {
                break;
            }

            size_t offset = from + (size_t)(cursor - chunk);
            bool continuation = ((unsigned char)*cursor & 0xC0) == 0x80;

            if ((plain || !continuation) &&
                matches_at(buffer, offset, cursor, available - (size_t)(cursor - chunk), query, length, &match->end)) {
                match->start = offset;
                return true;
            }

            cursor++;
        }

        from += (size_t)(end - chunk);
    }

    return false;
}

bool find_last(const Buffer *buffer, const char *query, size_t length, size_t from, size_t limit, Match *match) {
    enum { WINDOW = 64 * 1024 };

    while (limit > from) {
        size_t start = limit - from > WINDOW ? limit - WINDOW : from;
        size_t cursor = start;
        bool found = false;

        while (find_first(buffer, query, length, cursor, limit, match)) {
            found = true;
            cursor = match->start + 1;
        }

        // The last search failed, but it only writes `match` on success.
        if (found) {
            return true;
        }

        limit = start;
    }

    return false;
}
