#include "editor/text/allocate.h"
#include "parsing.h"
#include "platform/platform.h"

#include <string.h>

struct ShortCode {
    ShortCode *next;
    const Language *language;
    TSTree *tree;
    double used;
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
    *code = (ShortCode){.language = language, .length = length, .text = text};
    buffer_read(syntax->text, start, length, text);
    leave_out_children(code, node);

    return code;
}

static void free_code(ShortCode *code) {
    ts_tree_delete(code->tree);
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

// What was used in the last second stays, or more code than fits would be parsed again for every frame.
static void forget_oldest(Syntax *syntax, double now) {
    while (syntax->short_code_bytes > SHORT_CODE_BYTES) {
        ShortCode **oldest = NULL;

        for (size_t i = 0; i < SHORT_CODE_LISTS; i++) {
            for (ShortCode **place = &syntax->short_code[i]; *place; place = &(*place)->next) {
                if (!oldest || (*place)->used < (*oldest)->used) {
                    oldest = place;
                }
            }
        }

        if (!oldest || now - (*oldest)->used < 1) {
            return;
        }

        ShortCode *code = *oldest;
        *oldest = code->next;
        syntax->short_code_bytes -= size_of(code);
        free_code(code);
    }
}

void forget_short_code(Syntax *syntax) {
    for (size_t i = 0; i < SHORT_CODE_LISTS; i++) {
        for (ShortCode *code = syntax->short_code[i], *next; code; code = next) {
            next = code->next;
            free_code(code);
        }
    }
}

static TSTree *parse(TSParser *parser, const ShortCode *code) {
    ts_parser_set_language(parser, code->language->grammar);
    ts_parser_set_included_ranges(parser, code->ranges, code->range_count);

    return ts_parser_parse_string(parser, NULL, code->text, (uint32_t)code->length);
}

TSTree *tree_of_short_code(Syntax *syntax, const Language *language, TSNode node, size_t start) {
    ShortCode *code = new_code(syntax, language, node, start);
    ShortCode **place = place_of(syntax, code);
    double now = platform_time();

    if (*place) {
        free(code);
        code = *place;
    } else {
        *place = code;
        syntax->short_code_bytes += size_of(code);

        if (!syntax->code_parser) {
            syntax->code_parser = ts_parser_new();
        }

        code->tree = parse(syntax->code_parser, code);
    }

    code->used = now;
    forget_oldest(syntax, now);

    return ts_tree_copy(code->tree);
}
