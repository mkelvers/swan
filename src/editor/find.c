#include "find.h"

#include "editor/text/unicode.h"

enum { BLOCK = 32, NOT_ASCII = 0xFF };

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

static unsigned char case_bit(unsigned char lower) {
    return lower >= 'a' && lower <= 'z' ? 'a' - 'A' : 0;
}

static bool can_start(const char *text, size_t available, unsigned char first) {
    unsigned char byte = (unsigned char)text[0];

    if (first == NOT_ASCII) {
        return byte >= 0xC0;
    }

    if ((byte | case_bit(first)) == first) {
        return true;
    }

    // Only the Kelvin sign and the long s match an ASCII letter from outside ASCII. Their first byte alone is common in
    // some languages.
    const char *other = first == 'k' ? "\u212A" : first == 's' ? "\u017F" : NULL;

    return other && text[0] == other[0] && (available < 2 || text[1] == other[1]);
}

// In ASCII text, a match has its letters exactly as far apart as the query does.
static bool block_can_match(const char *text, unsigned char first, unsigned char last, size_t distance) {
    const unsigned char *starts = (const unsigned char *)text;
    const unsigned char *ends = starts + distance;
    unsigned char first_case = case_bit(first);
    unsigned char last_case = case_bit(last);
    unsigned char possible = 0;

    // Without an early exit, the compiler can compare many bytes at once.
    for (size_t i = 0; i < BLOCK; i++) {
        bool both = ((starts[i] | first_case) == first) & ((ends[i] | last_case) == last);
        possible |= both | (starts[i] | ends[i]) >> 7;
    }

    return possible;
}

bool find_first(const Buffer *buffer, const char *query, size_t length, size_t from, size_t limit, Match *match) {
    if (length == 0) {
        return false;
    }

    size_t size;
    uint32_t point = unicode_fold(unicode_decode(query, length, &size));
    unsigned char first = point < 0x80 ? (unsigned char)point : NOT_ASCII;
    size_t distance = 0;

    // Any further, and text between the two letters would go unseen by block_can_match.
    while (distance < BLOCK && distance + 1 < length && (unsigned char)query[distance + 1] < 0x80) {
        distance++;
    }

    unsigned char last = distance > 0 ? (unsigned char)unicode_fold((unsigned char)query[distance]) : first;

    while (from < limit) {
        size_t available;
        const char *chunk = buffer_chunk(buffer, from, &available);

        if (!chunk) {
            return false;
        }

        size_t end = limit - from < available ? limit - from : available;

        for (size_t start = 0; start < end; start += BLOCK) {
            if (available - start >= BLOCK + distance && !block_can_match(chunk + start, first, last, distance)) {
                continue;
            }

            size_t stop = end - start < BLOCK ? end : start + BLOCK;

            for (size_t i = start; i < stop; i++) {
                if (can_start(chunk + i, available - i, first) &&
                    matches_at(buffer, from + i, chunk + i, available - i, query, length, &match->end)) {
                    match->start = from + i;
                    return true;
                }
            }
        }

        from += end;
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
