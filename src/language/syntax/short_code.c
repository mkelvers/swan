#include "coloring.h"

#include "editor/text/allocate.h"
#include "parsing.h"
#include "platform/platform.h"

#include <string.h>

// The main thread parses for this long while it draws a frame, as the rest of the frame needs time too.
#define PARSE_SECONDS 0.0005
#define FRAME_SECONDS 0.008
// A frame is drawn soon after the colours are forgotten, and looks up everything that is still in sight. Finding out
// about brackets can come first, so what was used the last few times isn't old yet.
#define DRAWN_SECONDS 0.25
#define KEPT_ROUNDS 8

struct ShortCode {
    ShortCode *next;
    ShortCode *older;
    ShortCode *newer;
    Syntax *syntax; // NULL once the file is closed.
    const Language *language;
    TSTree *tree; // NULL until it is parsed.
    TSTree *result;
    bool waiting; // For the background.
    size_t round; // When it was used last.
    size_t length;
    const char *text;
    uint32_t range_count;
    TSRange ranges[]; // What is parsed of it, or none for all.
};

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
    *code = (ShortCode){.syntax = syntax, .language = language, .length = length, .text = text};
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

static ShortCode **place_of(Syntax *syntax, const ShortCode *code) {
    uint32_t hash = 2166136261u;

    for (size_t i = 0; i < code->length; i++) {
        hash = (hash ^ (unsigned char)code->text[i]) * 16777619u;
    }

    ShortCode **place = &syntax->short_code[hash % SHORT_CODE_LISTS];

    while (*place && !same_code(*place, code)) {
        place = &(*place)->next;
    }

    return place;
}

static size_t size_of(const ShortCode *code) {
    return sizeof *code + code->length;
}

static void unlink_code(Syntax *syntax, ShortCode *code) {
    *(code->older ? &code->older->newer : &syntax->oldest_code) = code->newer;
    *(code->newer ? &code->newer->older : &syntax->newest_code) = code->older;
}

static void make_newest(Syntax *syntax, ShortCode *code) {
    code->older = syntax->newest_code;
    code->newer = NULL;
    *(code->older ? &code->older->newer : &syntax->oldest_code) = code;
    syntax->newest_code = code;
    code->round = syntax->round;
}

// Frees little more than what came, so that no frame has to free everything that was scrolled past.
static void forget_oldest(Syntax *syntax, size_t came, double now) {
    bool drawn = now - syntax->round_start > DRAWN_SECONDS;
    size_t freed = 0;

    while (syntax->short_code_bytes > SHORT_CODE_BYTES && freed < came * 2) {
        ShortCode *code = syntax->oldest_code;

        if (code->waiting || code == syntax->newest_code || (!drawn && syntax->round - code->round < KEPT_ROUNDS)) {
            return;
        }

        *place_of(syntax, code) = code->next;
        unlink_code(syntax, code);
        freed += size_of(code);
        syntax->short_code_bytes -= size_of(code);
        free_code(code);
    }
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

void forget_short_code(Syntax *syntax) {
    for (ShortCode *code = syntax->newest_code, *older; code; code = older) {
        older = code->older;

        if (code->waiting) {
            unlink_code(syntax, code);
            code->syntax = NULL;
        }
    }

    if (syntax->newest_code) {
        platform_background(free_in_background, all_freed, syntax->newest_code);
    }
}

static TSTree *parse(TSParser *parser, const ShortCode *code) {
    ts_parser_set_language(parser, code->language->grammar);
    ts_parser_set_included_ranges(parser, code->ranges, code->range_count);

    return ts_parser_parse_string(parser, NULL, code->text, (uint32_t)code->length);
}

static void parse_in_background(void *context) {
    ShortCode *code = context;
    TSParser *parser = ts_parser_new();
    code->result = parse(parser, code);
    ts_parser_delete(parser);
}

static void parsed(void *context) {
    ShortCode *code = context;

    if (!code->syntax) {
        free_code(code);
        return;
    }

    code->waiting = false;
    code->tree = code->result;
    code->result = NULL;

    for (Syntax *file = code->syntax; file; file = file->around) {
        forget_waiting_blocks(file);
    }

    platform_redraw();
}

static bool parse_now(Syntax *syntax, ShortCode *code, double now) {
    static double frame;
    static double spent;

    if (now - frame > FRAME_SECONDS) {
        frame = now;
        spent = 0;
    }

    if (spent > PARSE_SECONDS) {
        return false;
    }

    if (!syntax->code_parser) {
        syntax->code_parser = ts_parser_new();
    }

    code->tree = parse(syntax->code_parser, code);
    spent += platform_time() - now;

    return true;
}

TSTree *tree_of_short_code(Syntax *syntax, const Language *language, TSNode node, size_t start) {
    double now = platform_time();

    if (syntax->blocks_forgotten) {
        syntax->blocks_forgotten = false;
        syntax->round++;
        syntax->round_start = now;
    }

    ShortCode *code = new_code(syntax, language, node, start);
    ShortCode **place = place_of(syntax, code);

    if (*place) {
        free(code);
        code = *place;
        unlink_code(syntax, code);
        make_newest(syntax, code);
    } else {
        *place = code;
        syntax->short_code_bytes += size_of(code);
        make_newest(syntax, code);

        if (!parse_now(syntax, code, now)) {
            code->waiting = true;
            platform_background(parse_in_background, parsed, code);
        }

        forget_oldest(syntax, size_of(code), now);
    }

    return code->tree ? ts_tree_copy(code->tree) : NULL;
}
