#include "coloring.h"

#include "editor/text/allocate.h"
#include "parsing.h"
#include "platform/platform.h"

#include <string.h>

// Enough for a page of ordinary Markdown, which would show without its colours for a frame otherwise.
#define PARSE_SECONDS 0.0015
// Many small pieces are parsed together, but a few long ones by different threads.
#define BATCH_BYTES LONG_LINE_BYTES
#define BATCH_LIMIT 64

struct ShortCode {
    ShortCode *next;
    ShortCode *older;
    ShortCode *newer;
    ShortCode *batch;
    const Language *language;
    TSTree *tree; // NULL until it is parsed.
    TSTree *result;
    bool waiting; // For the background.
    size_t used; // The count of uses when it was used last.
    size_t length;
    const char *text;
    uint32_t range_count;
    TSRange ranges[]; // What is parsed of it, or none for all.
};

KeptCode kept;

static struct {
    double spent;
    ShortCode *batch;
    size_t batch_count;
    size_t batch_bytes;
    ShortCode *thrown_out;
} frame;

static TSPoint point_within(TSPoint point, TSPoint start) {
    return (TSPoint){point.row - start.row, point.row == start.row ? point.column - start.column : point.column};
}

// What is in a node of code isn't code, such as the > at the start of each line in a quotation.
static void leave_out_children(ShortCode *code, TSNode node) {
    uint32_t count = ts_node_named_child_count(node);
    uint32_t base = ts_node_start_byte(node);
    TSPoint origin = ts_node_start_point(node);
    TSRange range = {0};

    for (uint32_t i = 0; count > 0 && i <= count; i++) {
        TSNode child = i < count ? ts_node_named_child(node, i) : node;
        range.end_byte = (i < count ? ts_node_start_byte(child) : ts_node_end_byte(node)) - base;
        range.end_point = point_within(i < count ? ts_node_start_point(child) : ts_node_end_point(node), origin);

        if (range.end_byte > range.start_byte) {
            code->ranges[code->range_count++] = range;
        }

        range.start_byte = ts_node_end_byte(child) - base;
        range.start_point = point_within(ts_node_end_point(child), origin);
    }
}

static ShortCode *new_code(Syntax *syntax, const Language *language, TSNode node, size_t start) {
    size_t length = ts_node_end_byte(node) - ts_node_start_byte(node);
    size_t ranges = (ts_node_named_child_count(node) + 1) * sizeof(TSRange);
    ShortCode *code = allocate(sizeof *code + ranges + length);
    char *text = (char *)code->ranges + ranges;
    *code = (ShortCode){.language = language, .length = length, .text = text};
    buffer_read(syntax->text, start, length, text);
    leave_out_children(code, node);

    return code;
}

static void free_code(ShortCode *code) {
    ts_tree_delete(code->tree);
    ts_tree_delete(code->result);
    free(code);
}

static bool same_code(const ShortCode *a, const ShortCode *b) {
    return a->language == b->language && a->length == b->length && a->range_count == b->range_count &&
           memcmp(a->text, b->text, a->length) == 0 &&
           memcmp(a->ranges, b->ranges, a->range_count * sizeof *a->ranges) == 0;
}

static ShortCode **place_of(const ShortCode *code) {
    uint32_t hash = 2166136261u;

    for (size_t i = 0; i < code->length; i++) {
        hash = (hash ^ (unsigned char)code->text[i]) * 16777619u;
    }

    ShortCode **place = &kept.lists[hash % SHORT_CODE_LISTS];

    while (*place && !same_code(*place, code)) {
        place = &(*place)->next;
    }

    return place;
}

static size_t size_of(const ShortCode *code) {
    return sizeof *code + code->length;
}

static void unlink_code(ShortCode *code) {
    *(code->older ? &code->older->newer : &kept.oldest) = code->newer;
    *(code->newer ? &code->newer->older : &kept.newest) = code->older;
}

static void make_newest(ShortCode *code) {
    code->older = kept.newest;
    code->newer = NULL;
    *(code->older ? &code->older->newer : &kept.oldest) = code;
    kept.newest = code;
    code->used = ++kept.uses;
}

static void free_in_background(void *context) {
    for (ShortCode *code = context, *older; code; code = older) {
        older = code->older;
        free_code(code);
    }
}

static void all_freed(void *context) {
    (void)context;
}

static void forget(ShortCode *code) {
    *place_of(code) = code->next;
    unlink_code(code);
    kept.bytes -= size_of(code);
    kept.forgotten = code->used;
    code->older = frame.thrown_out;
    frame.thrown_out = code;
}

// What the last frame showed stays, or an edit would take its colours away.
static void forget_oldest(void) {
    size_t shown = kept.shown < kept.shown_before ? kept.shown : kept.shown_before;

    while (kept.bytes > SHORT_CODE_BYTES && !kept.oldest->waiting && kept.oldest->used <= shown) {
        forget(kept.oldest);
    }
}

static TSTree *parse(TSParser *parser, const ShortCode *code) {
    ts_parser_set_language(parser, code->language->grammar);
    ts_parser_set_included_ranges(parser, code->ranges, code->range_count);

    return ts_parser_parse_string(parser, NULL, code->text, (uint32_t)code->length);
}

static void parse_in_background(void *context) {
    TSParser *parser = ts_parser_new();

    for (ShortCode *code = context; code; code = code->batch) {
        code->result = parse(parser, code);
    }

    ts_parser_delete(parser);
}

static void parsed(void *context) {
    for (ShortCode *code = context; code; code = code->batch) {
        code->waiting = false;

        if (!code->tree) {
            code->tree = code->result;
            code->result = NULL;
        }
    }

    kept.arrived++;
    platform_redraw();
}

static void send_batch(void) {
    if (frame.batch) {
        platform_background(parse_in_background, parsed, frame.batch);
    }

    frame.batch = NULL;
    frame.batch_count = 0;
    frame.batch_bytes = 0;
}

static void parse_later(ShortCode *code) {
    code->waiting = true;
    code->batch = frame.batch;
    frame.batch = code;
    frame.batch_count++;
    frame.batch_bytes += code->length;

    if (frame.batch_count == BATCH_LIMIT || frame.batch_bytes > BATCH_BYTES) {
        send_batch();
    }
}

void syntax_frame_drawn(void) {
    send_batch();

    if (frame.thrown_out) {
        platform_background(free_in_background, all_freed, frame.thrown_out);
        frame.thrown_out = NULL;
    }

    // A frame without any changes nothing.
    if (kept.shown < SIZE_MAX) {
        kept.shown_before = kept.shown;
        kept.shown = SIZE_MAX;
    }

    frame.spent = 0;
}

void show_short_code(size_t since) {
    kept.shown = since < kept.shown ? since : kept.shown;
}

static void parse_now(ShortCode *code) {
    static TSParser *parser;

    if (!parser) {
        parser = ts_parser_new();
    }

    double start = platform_time();
    code->tree = parse(parser, code);
    frame.spent += platform_time() - start;
}

TSTree *tree_of_short_code(Syntax *syntax, const Language *language, TSNode node, size_t start) {
    ShortCode *code = new_code(syntax, language, node, start);
    ShortCode **place = place_of(code);

    if (*place) {
        free(code);
        code = *place;
        unlink_code(code);
        make_newest(code);
    } else {
        *place = code;
        kept.bytes += size_of(code);
        kept.added += size_of(code);
        make_newest(code);

        if ((kept.can_wait || frame.spent >= PARSE_SECONDS) && !kept.needed) {
            parse_later(code);
        }

        forget_oldest();
    }

    if (!code->tree && (!code->waiting || kept.needed)) {
        parse_now(code);
    }

    kept.missing |= !code->tree;

    return code->tree ? ts_tree_copy(code->tree) : NULL;
}
