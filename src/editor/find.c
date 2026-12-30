#include "find.h"

#include "editor/text/allocate.h"
#include "editor/text/unicode.h"

enum { BLOCK = 32, NOT_ASCII = 0xFF };

typedef struct {
    const Buffer *buffer;
    size_t offset;
    const char *text;
    size_t available;
    char joined[4];
} Reader;

static Reader reader_at(const Buffer *buffer, size_t offset) {
    Reader reader = {.buffer = buffer, .offset = offset};
    reader.text = buffer_chunk(buffer, offset, &reader.available);

    return reader;
}

// Returns false at the end of the text.
static bool read_character(Reader *reader, uint32_t *folded) {
    if (reader->available < sizeof reader->joined) {
        // A piece may cut the character.
        size_t length = buffer_read(reader->buffer, reader->offset, sizeof reader->joined, reader->joined);

        if (length == 0) {
            return false;
        }

        size_t size;
        *folded = unicode_fold(unicode_decode(reader->joined, length, &size));
        *reader = reader_at(reader->buffer, reader->offset + size);

        return true;
    }

    unsigned char byte = (unsigned char)*reader->text;
    size_t size = 1;

    if (byte < 0x80) {
        *folded = byte - 'A' < 26u ? byte + 32u : byte;
    } else {
        *folded = unicode_fold(unicode_decode(reader->text, reader->available, &size));
    }

    reader->offset += size;
    reader->text += size;
    reader->available -= size;

    return true;
}

// Has only as much of the query as was needed yet, because the query can be as long as the text.
typedef struct {
    const char *query;
    size_t left;
    size_t count;
    size_t capacity;
    uint32_t *characters;
    size_t *kept; // For each number of characters, how many of the last ones are also the first ones.
} Pattern;

// Not inlined, because the compiler makes slower code for the loop of find_first with this in it.
__attribute__((noinline)) static void read_pattern(Pattern *pattern, size_t count) {
    while (pattern->count < count && pattern->left > 0) {
        if (pattern->count == pattern->capacity) {
            pattern->capacity = pattern->capacity * 2 + 32;
            pattern->characters = reallocate(pattern->characters, pattern->capacity * sizeof *pattern->characters);
            pattern->kept = reallocate(pattern->kept, (pattern->capacity + 1) * sizeof *pattern->kept);
            pattern->kept[0] = 0;
        }

        size_t size;
        uint32_t character = unicode_fold(unicode_decode(pattern->query, pattern->left, &size));
        size_t kept = pattern->kept[pattern->count];

        while (kept > 0 && pattern->characters[kept] != character) {
            kept = pattern->kept[kept];
        }

        bool repeats = pattern->count > 0 && pattern->characters[kept] == character;
        pattern->characters[pattern->count++] = character;
        pattern->kept[pattern->count] = kept + repeats;
        pattern->query += size;
        pattern->left -= size;
    }
}

// If not, a new start moves on by at least half of what matched, and looking at the rest again costs little.
static bool repeats_often(const Pattern *pattern, size_t matched) {
    return pattern->kept[matched] * 2 > matched;
}

static bool starts_character(const Buffer *buffer, size_t offset) {
    char byte;

    return buffer_read(buffer, offset, 1, &byte) == 1 && ((unsigned char)byte & 0xC0) != 0x80;
}

static size_t move_start(Reader *start, size_t matched, size_t kept) {
    for (uint32_t left; matched > kept; matched--) {
        read_character(start, &left);
    }

    return kept;
}

// Knuth-Morris-Pratt, which reads the text once however often the query repeats itself. It gives up where the query no
// longer repeats itself, and moves `from` there.
__attribute__((noinline)) static bool find_repeating(const Buffer *buffer, Pattern *pattern, size_t *from,
                                                     size_t limit, Match *match) {
    Reader start = reader_at(buffer, *from);
    Reader reader = start;
    size_t matched = 0;

    while (start.offset < limit) {
        uint32_t character;

        if (!read_character(&reader, &character)) {
            *from = limit;
            return false;
        }

        if (matched == pattern->count) {
            read_pattern(pattern, matched + 1);
        }

        while (pattern->characters[matched] != character && repeats_often(pattern, matched)) {
            matched = move_start(&start, matched, pattern->kept[matched]);
        }

        if (pattern->characters[matched] != character) {
            move_start(&start, matched, pattern->kept[matched]);
            break;
        }

        matched++;

        if (matched == pattern->count && pattern->left == 0) {
            // In damaged text, a match can begin with a byte from the middle of a character.
            if (starts_character(buffer, start.offset)) {
                *match = (Match){start.offset, reader.offset};
                return true;
            }

            matched = move_start(&start, matched, pattern->kept[matched]);
        }
    }

    *from = start.offset;

    return false;
}

// `text` holds the first `available` bytes at `offset`.
static bool matches_at(const Buffer *buffer, size_t offset, const char *text, size_t available, const char *query,
                       size_t length, size_t *matched, size_t *end) {
    *matched = 0;

    for (size_t position = 0; position < length; ++*matched) {
        char bytes[4];

        // Reading the buffer is slow, so this is only for characters that a piece may cut.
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

// In ASCII text, a match has its letters as far apart as the query does. Any other byte counts as a possible match.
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
    enum { PATIENCE = 64 };

    if (length == 0) {
        return false;
    }

    size_t size;
    uint32_t point = unicode_fold(unicode_decode(query, length, &size));
    unsigned char first = point < 0x80 ? (unsigned char)point : NOT_ASCII;
    size_t distance = 0;

    // Text between two blocks that are further apart would go unseen by block_can_match.
    while (distance < BLOCK && distance + 1 < length && (unsigned char)query[distance + 1] < 0x80) {
        distance++;
    }

    unsigned char last = distance > 0 ? (unsigned char)unicode_fold((unsigned char)query[distance]) : first;
    Pattern pattern = {.query = query, .left = length};
    size_t begin = from;
    size_t wasted = 0;
    bool found = false;

    while (!found && from < limit) {
        size_t available;
        const char *chunk = buffer_chunk(buffer, from, &available);

        if (!chunk) {
            break;
        }

        size_t end = limit - from < available ? limit - from : available;

        for (size_t start = 0; start < end; start += BLOCK) {
            if (available - start >= BLOCK + distance && !block_can_match(chunk + start, first, last, distance)) {
                continue;
            }

            size_t stop = end - start < BLOCK ? end : start + BLOCK;

            for (size_t i = start; i < stop && end > 0; i++) {
                if (!can_start(chunk + i, available - i, first)) {
                    continue;
                }

                size_t matched;

                if (matches_at(buffer, from + i, chunk + i, available - i, query, length, &matched, &match->end)) {
                    match->start = from + i;
                    found = true;
                    end = 0;
                    continue;
                }

                // Reading the same text a few times takes less time than making the pattern.
                if (matched > 1 && wasted > PATIENCE + 2 * (from + i - begin)) {
                    read_pattern(&pattern, matched);

                    if (repeats_often(&pattern, matched)) {
                        from += i;
                        begin = from;
                        // After that, block_can_match gets another try, because it is much faster where it can skip the
                        // text.
                        size_t most = 16 * (wasted + matched);
                        found = find_repeating(buffer, &pattern, &from, limit - from > most ? from + most : limit, match);
                        // Going on for a few characters doesn't make up for a long match before them.
                        size_t paid = 2 * (from - begin);
                        wasted = wasted > paid ? wasted - paid : 0;
                        begin = from;
                        end = 0;
                    }
                }

                wasted += matched;
            }
        }

        from += end;
    }

    // A search for every match in a large file calls this very often, so it skips `free` where it can.
    if (pattern.capacity > 0) {
        free(pattern.characters);
        free(pattern.kept);
    }

    return found;
}

static bool can_overlap_itself(const char *query, size_t length) {
    size_t size;
    uint32_t first = unicode_fold(unicode_decode(query, length, &size));

    for (size_t i = size; i < length; i += size) {
        if (unicode_fold(unicode_decode(query + i, length - i, &size)) == first) {
            return true;
        }
    }

    return false;
}

bool find_covered(const Buffer *buffer, const char *query, size_t length, size_t from, size_t limit, Match *match) {
    if (!find_first(buffer, query, length, from, limit, match)) {
        return false;
    }

    if (!can_overlap_itself(query, length)) {
        return true;
    }

    Pattern pattern = {.query = query, .left = length};
    read_pattern(&pattern, length);
    Reader start = reader_at(buffer, match->start);
    Reader reader = start;
    size_t matched = 0;
    uint32_t character;

    while (start.offset < match->end && match->end < limit && read_character(&reader, &character)) {
        while (matched > 0 && pattern.characters[matched] != character) {
            matched = move_start(&start, matched, pattern.kept[matched]);
        }

        if (pattern.characters[matched] != character) {
            start = reader;
            continue;
        }

        matched++;

        if (matched == pattern.count) {
            // In damaged text, it can begin with a byte from the middle of a character.
            if (starts_character(buffer, start.offset)) {
                match->end = reader.offset;
            }

            matched = move_start(&start, matched, pattern.kept[matched]);
        }
    }

    free(pattern.characters);
    free(pattern.kept);

    return true;
}

bool find_last(const Buffer *buffer, const char *query, size_t length, size_t from, size_t limit, Match *match) {
    enum { LARGEST = 64 * 1024 };
    // Small at first, because every match in it can be long.
    size_t window = 256;

    while (limit > from) {
        size_t start = limit - from > window ? limit - window : from;

        if (find_first(buffer, query, length, start, limit, match)) {
            // A failed search leaves `match` as it is.
            for (size_t low = match->start + 1; low < limit;) {
                size_t middle = low + (limit - low) / 2;

                if (find_first(buffer, query, length, middle, limit, match)) {
                    low = match->start + 1;
                } else {
                    limit = middle;
                }
            }

            return true;
        }

        limit = start;
        window = window < LARGEST ? window * 2 : window;
    }

    return false;
}
