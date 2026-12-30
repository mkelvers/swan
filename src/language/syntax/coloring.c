#include "coloring.h"

#include "editor/text/allocate.h"
#include "parsing.h"
#include "rules.h"

#include <string.h>

static void forget_oldest_block(Syntax *syntax) {
    Block *block = &syntax->blocks[syntax->oldest_block];
    syntax->oldest_block = (syntax->oldest_block + 1) % BLOCK_LIMIT;
    syntax->block_count--;
    syntax->block_bytes -= block->end - block->start;
    free(block->kinds);
}

void forget_blocks(Syntax *syntax) {
    while (syntax->block_count > 0) {
        forget_oldest_block(syntax);
    }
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

    if (x->depth != y->depth) {
        return x->depth < y->depth ? -1 : 1;
    }

    return (x->rule > y->rule) - (x->rule < y->rule);
}

static void add_match(Syntax *syntax, Match match) {
    if (syntax->match_count == syntax->match_capacity) {
        syntax->match_capacity = syntax->match_count ? syntax->match_count * 2 : 256;
        syntax->matches = reallocate(syntax->matches, syntax->match_capacity * sizeof *syntax->matches);
    }

    syntax->matches[syntax->match_count++] = match;
}

// The tree is of the text from the base on.
typedef struct {
    const Language *language;
    const TSTree *tree;
    size_t base;
    int depth;
} Layer;

static void add_layer(Syntax *syntax, Layer layer, size_t start, size_t end);

static void add_short_code(Syntax *syntax, Layer around, const Language *language, TSNode node, size_t start,
                           size_t end) {
    size_t base = around.base + ts_node_start_byte(node);
    TSTree *tree = tree_of_short_code(syntax, language, node, base);

    if (tree) {
        add_layer(syntax, (Layer){language, tree, base, around.depth + 1}, start, end);
        ts_tree_delete(tree);
    }
}

static Syntax *part_of(Syntax *syntax, const Language *language, size_t start, size_t end, int depth) {
    Part *part = NULL;

    for (size_t i = 0; i < syntax->part_count && !part; i++) {
        Part *other = &syntax->parts[i];
        part = other->syntax->language == language && other->start < end && other->end > start ? other : NULL;
    }

    if (part && part->current && part->start == start && part->end == end) {
        return part->syntax;
    }

    Buffer *text = buffer_copy(syntax->text);
    buffer_replace(text, end, buffer_length(text), "", 0);
    buffer_replace(text, 0, start, "", 0);

    if (part) {
        syntax_update(part->syntax, text);
    } else {
        if (syntax->part_count == PART_LIMIT) {
            syntax_close(syntax->parts[0].syntax);
            memmove(syntax->parts, syntax->parts + 1, --syntax->part_count * sizeof *syntax->parts);
        }

        part = &syntax->parts[syntax->part_count++];
        part->syntax = open_code(syntax, language, text, depth);
    }

    buffer_free(text);
    part->start = start;
    part->end = end;
    part->current = true;

    return part->syntax;
}

static void add_long_code(Syntax *syntax, Layer around, const Language *language, size_t from, size_t to,
                          size_t start, size_t end) {
    int depth = around.depth + 1;
    Syntax *part = part_of(syntax, language, from, to, syntax->depth + depth);
    size_t count = find_matches(part, start > from ? start - from : 0, (end < to ? end : to) - from);

    for (size_t i = 0; i < count; i++) {
        Match match = part->matches[i];
        match.start += from;
        match.end += from;
        match.depth += depth;
        add_match(syntax, match);
    }
}

static void add_code(Syntax *syntax, Layer around, const TSQueryMatch *match, TSQueryCapture capture, size_t start,
                     size_t end) {
    size_t from = around.base + ts_node_start_byte(capture.node);
    size_t to = around.base + ts_node_end_byte(capture.node);

    if (from >= end || to <= start || from == to || syntax->depth + around.depth + 1 >= DEPTH_LIMIT) {
        return;
    }

    const Language *language = language_of_code(around.language, match, capture.index, syntax->text, around.base);

    if (!language) {
        return;
    }

    add_match(syntax, (Match){from, to, match->pattern_index, CODE, around.depth, language});

    // The short ones can be parsed while drawing, so that they have their colours at once.
    if (to - from <= LONG_LINE_BYTES) {
        add_short_code(syntax, around, language, capture.node, start, end);
    } else {
        add_long_code(syntax, around, language, from, to, start, end);
    }
}

static void add_layer(Syntax *syntax, Layer layer, size_t start, size_t end) {
    const Language *language = layer.language;

    if (!syntax->cursors[layer.depth]) {
        syntax->cursors[layer.depth] = ts_query_cursor_new();
    }

    TSQueryCursor *cursor = syntax->cursors[layer.depth];
    TSQueryMatch match;
    ts_query_cursor_set_byte_range(cursor, (uint32_t)(start > layer.base ? start - layer.base : 0),
                                   (uint32_t)(end - layer.base));
    ts_query_cursor_exec(cursor, language->rules, ts_tree_root_node(layer.tree));

    while (ts_query_cursor_next_match(cursor, &match)) {
        if (!conditions_hold(language->rules, &match, syntax->text, layer.base)) {
            continue;
        }

        for (uint16_t i = 0; i < match.capture_count; i++) {
            TSQueryCapture capture = match.captures[i];
            Match found = {
                .start = layer.base + ts_node_start_byte(capture.node),
                .end = layer.base + ts_node_end_byte(capture.node),
                .rule = match.pattern_index,
                .kind = language->kinds[capture.index],
                .depth = layer.depth,
            };

            if (found.kind == NO_KIND || found.kind == LANGUAGE_NAME) {
                continue;
            }

            if (found.kind == CODE) {
                add_code(syntax, layer, &match, capture, start, end);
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

            add_match(syntax, found);
        }
    }
}

static void add_around_gap(Syntax *syntax, Layer layer, size_t start, size_t end) {
    Change gap = syntax->gap;
    size_t moved = gap.old_end - gap.new_end;

    // What reaches into the gap and past it is found at its first byte.
    if (start < gap.new_end) {
        add_layer(syntax, layer, start < gap.start ? start : gap.start, end <= gap.start ? end : gap.start + 1);
    }

    if (end > gap.new_end) {
        add_layer(syntax, layer, (start > gap.new_end ? start : gap.new_end) + moved, end + moved);
    }
}

static void close_gap(Syntax *syntax) {
    Change gap = syntax->gap;
    size_t moved = gap.old_end - gap.new_end;
    size_t count = 0;

    for (size_t i = 0; i < syntax->match_count; i++) {
        Match match = syntax->matches[i];
        match.start = match.start >= gap.old_end ? match.start - moved
                      : match.start >= gap.start ? gap.new_end
                                                 : match.start;
        match.end = match.end >= gap.old_end ? match.end - moved
                    : match.end > gap.start  ? gap.new_end
                                             : match.end;

        if (match.start < match.end) {
            syntax->matches[count++] = match;
        }
    }

    syntax->match_count = count;
}

size_t find_matches(Syntax *syntax, size_t start, size_t end) {
    syntax->match_count = 0;

    if (!syntax->tree) {
        return 0;
    }

    Layer layer = {syntax->language, syntax->tree, 0, 0};

    if (syntax->newest) {
        add_around_gap(syntax, layer, start, end);
    } else {
        add_layer(syntax, layer, start, end);
    }

    qsort(syntax->matches, syntax->match_count, sizeof *syntax->matches, by_place);

    // They have to be in order before that, as those cut at the gap can end up at the same place.
    if (syntax->newest) {
        close_gap(syntax);
    }

    return syntax->match_count;
}

static size_t start_of(const Buffer *text, size_t line) {
    return line < buffer_line_count(text) ? buffer_line_start(text, line) : buffer_length(text);
}

static bool is_long(const Buffer *text, size_t line) {
    return start_of(text, line + 1) - start_of(text, line) > PIECE_BYTES * 2;
}

static Block new_block(Syntax *syntax, size_t offset) {
    const Buffer *text = newest_text(syntax);
    size_t line = buffer_line_at(text, offset);
    bool in_pieces = is_long(text, line);
    size_t first = in_pieces ? line : line / BLOCK_LINES * BLOCK_LINES;
    size_t next = in_pieces ? line + 1 : first + BLOCK_LINES;
    size_t piece = in_pieces ? PIECE_BYTES : BLOCK_BYTES;

    if (!in_pieces && start_of(text, next) - start_of(text, first) > BLOCK_BYTES) {
        size_t group = first;
        size_t after = next;
        piece = LONG_LINE_BYTES;

        // Without the long lines around it, of which much less may be in sight.
        for (first = line; first > group && !is_long(text, first - 1);) {
            first--;
        }

        for (next = line + 1; next < after && !is_long(text, next);) {
            next++;
        }
    }

    size_t start = start_of(text, first);
    size_t end = start_of(text, next);
    start += (offset - start) / piece * piece;
    end = end - start < piece ? end : start + piece;
    Block block = {
        .start = start,
        .end = end,
        .kinds = allocate(end - start),
        .arrived = kept.arrived,
        .added = kept.added,
        .since = kept.uses,
    };
    memset(block.kinds, KIND_TEXT, end - start);
    show_short_code(block.since);
    kept.missing = false;
    size_t count = find_matches(syntax, start, end);
    block.waiting = kept.missing;
    block.colored = !block.waiting;
    block.since = kept.uses == block.since ? SIZE_MAX : block.since;

    for (size_t i = 0; i < count; i++) {
        Match match = syntax->matches[i];
        size_t from = match.start > start ? match.start : start;
        size_t to = match.end < end ? match.end : end;

        if (from < to && match.kind != CODE) {
            memset(block.kinds + from - start, match.kind, to - from);
        }
    }

    return block;
}

static bool has_short_code(const Block *block) {
    if (block->since == SIZE_MAX) {
        return true;
    }

    // One that stays in sight keeps all code that was used after it, such as what you type beside it.
    bool old = kept.added - block->added > SHORT_CODE_BYTES;

    return !old && block->since >= kept.forgotten && (!block->waiting || block->arrived == kept.arrived);
}

static Block *find_block(Syntax *syntax, size_t offset) {
    for (size_t i = 0; i < syntax->block_count; i++) {
        size_t index = (syntax->latest_block + i) % syntax->block_count;
        Block *block = &syntax->blocks[(syntax->oldest_block + index) % BLOCK_LIMIT];

        if (offset >= block->start && offset < block->end) {
            syntax->latest_block = index;
            return block;
        }
    }

    return NULL;
}

Kind syntax_kind_at(Syntax *syntax, size_t offset) {
    if (!syntax || !syntax->tree || offset >= buffer_length(newest_text(syntax))) {
        return KIND_TEXT;
    }

    if (!syntax->blocks) {
        syntax->blocks = allocate(BLOCK_LIMIT * sizeof *syntax->blocks);
    }

    Block *found = find_block(syntax, offset);
    unsigned char *kinds = NULL;

    if (found && has_short_code(found)) {
        show_short_code(found->since);
        return (Kind)found->kinds[offset - found->start];
    }

    if (found) {
        syntax->block_bytes -= found->end - found->start;
        found->end = found->start;

        if (found->colored) {
            kinds = found->kinds;
            found->kinds = NULL;
        }
    }

    // This can finish the parse of a part, which forgets every block.
    kept.can_wait = found;
    Block block = new_block(syntax, offset);
    size_t size = block.end - block.start;

    if (block.waiting && kinds) {
        memcpy(block.kinds, kinds, size);
        block.colored = true;
    }

    free(kinds);

    while (syntax->block_count == BLOCK_LIMIT ||
           (syntax->block_count > 0 && syntax->block_bytes + size > BLOCKS_BYTES)) {
        forget_oldest_block(syntax);
    }

    syntax->latest_block = syntax->block_count++;
    syntax->blocks[(syntax->oldest_block + syntax->latest_block) % BLOCK_LIMIT] = block;
    syntax->block_bytes += size;

    return (Kind)block.kinds[offset - block.start];
}
