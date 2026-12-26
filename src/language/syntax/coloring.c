#include "coloring.h"

#include "editor/text/allocate.h"
#include "rules.h"

#include <string.h>

void forget_blocks(Syntax *syntax) {
    for (size_t i = 0; i < syntax->block_count; i++) {
        free(syntax->blocks[i].kinds);
    }

    syntax->block_count = 0;
}

static bool is_uppercase(const Buffer *text, size_t start, size_t end) {
    char name[64];
    size_t length = buffer_read(text, start, end - start < sizeof name ? end - start : sizeof name, name);
    bool upper = length > 0 && name[0] >= 'A' && name[0] <= 'Z';

    for (size_t i = 1; upper && i < length; i++) {
        upper = (name[i] >= 'A' && name[i] <= 'Z') || (name[i] >= '0' && name[i] <= '9') || name[i] == '_';
    }

    return upper;
}

static bool is_capitalized(const Buffer *text, size_t start) {
    char first;

    return buffer_read(text, start, 1, &first) == 1 && first >= 'A' && first <= 'Z';
}

static int by_place(const void *a, const void *b) {
    const Match *x = a;
    const Match *y = b;

    if (x->start != y->start) {
        return x->start < y->start ? -1 : 1;
    }

    // The one inside comes last, so that it is painted over the one around it.
    if (x->end != y->end) {
        return x->end > y->end ? -1 : 1;
    }

    return (x->rule > y->rule) - (x->rule < y->rule);
}

size_t find_matches(Syntax *syntax, size_t start, size_t end) {
    size_t count = 0;
    TSQueryMatch match;
    ts_query_cursor_set_byte_range(syntax->cursor, (uint32_t)start, (uint32_t)end);
    ts_query_cursor_exec(syntax->cursor, syntax->language->rules, ts_tree_root_node(syntax->tree));

    while (ts_query_cursor_next_match(syntax->cursor, &match)) {
        for (uint16_t i = 0; i < match.capture_count; i++) {
            TSQueryCapture capture = match.captures[i];
            Match found = {
                .start = ts_node_start_byte(capture.node),
                .end = ts_node_end_byte(capture.node),
                .rule = match.pattern_index,
                .kind = syntax->language->kinds[capture.index],
            };

            if (found.kind == NO_KIND) {
                continue;
            }

            if (found.kind == CONSTANT_IF_UPPERCASE) {
                if (!is_uppercase(syntax->text, found.start, found.end)) {
                    continue;
                }

                found.kind = KIND_CONSTANT;
            } else if (found.kind == TYPE_IF_CAPITALIZED) {
                if (!is_capitalized(syntax->text, found.start)) {
                    continue;
                }

                found.kind = KIND_TYPE;
            }

            if (count == syntax->match_capacity) {
                syntax->match_capacity = count ? count * 2 : 256;
                syntax->matches = reallocate(syntax->matches, syntax->match_capacity * sizeof *syntax->matches);
            }

            syntax->matches[count++] = found;
        }
    }

    qsort(syntax->matches, count, sizeof *syntax->matches, by_place);

    return count;
}

static Block new_block(Syntax *syntax, size_t offset) {
    const Buffer *text = syntax->text;
    size_t line = buffer_line_at(text, offset) / BLOCK_LINES * BLOCK_LINES;
    size_t next = line + BLOCK_LINES;
    size_t start = buffer_line_start(text, line);
    size_t end = next < buffer_line_count(text) ? buffer_line_start(text, next) : buffer_length(text);

    if (end - start > BLOCK_BYTES) {
        start += (offset - start) / LONG_LINE_BYTES * LONG_LINE_BYTES;
        end = end - start < LONG_LINE_BYTES ? end : start + LONG_LINE_BYTES;
    }

    Block block = {start, end, allocate(end - start)};
    memset(block.kinds, KIND_TEXT, end - start);
    size_t count = find_matches(syntax, start, end);

    for (size_t i = 0; i < count; i++) {
        Match match = syntax->matches[i];
        size_t from = match.start > start ? match.start : start;
        size_t to = match.end < end ? match.end : end;

        if (from < to) {
            memset(block.kinds + from - start, match.kind, to - from);
        }
    }

    return block;
}

Kind syntax_kind_at(Syntax *syntax, size_t offset) {
    if (!syntax || !syntax->tree || offset >= buffer_length(syntax->text)) {
        return KIND_TEXT;
    }

    size_t index;

    for (size_t i = 0; i < syntax->block_count; i++) {
        index = (syntax->latest_block + i) % syntax->block_count;
        const Block *block = &syntax->blocks[index];

        if (offset >= block->start && offset < block->end) {
            syntax->latest_block = index;
            return (Kind)block->kinds[offset - block->start];
        }
    }

    if (syntax->block_count < BLOCK_LIMIT) {
        index = syntax->block_count++;
    } else {
        index = (syntax->latest_block + 1) % BLOCK_LIMIT;
        free(syntax->blocks[index].kinds);
    }

    syntax->blocks[index] = new_block(syntax, offset);
    syntax->latest_block = index;

    return (Kind)syntax->blocks[index].kinds[offset - syntax->blocks[index].start];
}
