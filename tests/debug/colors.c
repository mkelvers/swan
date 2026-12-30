// colors <text> <language> [<what it is called> <language> <parser.so> <highlights.scm>]...
// What the colours of a text should be: it parses everything at once and keeps nothing. This has none of Swan's code, so
// that a mistake there can't be here too. The rules for the names in highlights.scm are in docs/internals/languages.md.
#include <dlfcn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tree_sitter/api.h>

typedef struct {
    const char *called;
    const char *name;
    const char *parser;
    const char *rules_path;
    const TSLanguage *grammar;
    TSQuery *rules;
} Language;
typedef struct {
    size_t start;
    size_t end;
    int depth;
    uint32_t rule;
    const char *kind;
} Paint;

static Language languages[64];
static size_t language_count;
static Paint *paints;
static size_t paint_count;
static char *text;
static size_t text_length;

static char *read_file(const char *path, size_t *length) {
    FILE *file = fopen(path, "rb");

    if (!file) {
        printf("{\"error\":\"%s can't be read\"}\n", path);
        exit(0);
    }

    fseek(file, 0, SEEK_END);
    *length = (size_t)ftell(file);
    rewind(file);
    char *bytes = malloc(*length + 1);
    *length = fread(bytes, 1, *length, file);
    bytes[*length] = 0;
    fclose(file);

    return bytes;
}

static Language *find(const char *name, size_t length) {
    for (size_t i = 0; i < language_count; i++) {
        Language *language = &languages[i];

        if (strlen(language->called) != length || strncasecmp(language->called, name, length) != 0) {
            continue;
        }

        if (!language->rules) {
            char function[128];
            snprintf(function, sizeof function, "tree_sitter_%s", language->name);
            void *library = dlopen(language->parser, RTLD_NOW | RTLD_LOCAL);
            const TSLanguage *(*grammar)(void) = library ? (const TSLanguage *(*)(void))dlsym(library, function) : NULL;
            size_t size;
            uint32_t at;
            TSQueryError error;
            char *rules = read_file(language->rules_path, &size);
            language->grammar = grammar ? grammar() : NULL;
            language->rules =
                language->grammar ? ts_query_new(language->grammar, rules, (uint32_t)size, &at, &error) : NULL;
        }

        return language->rules ? language : NULL;
    }

    return NULL;
}

// NULL if the name stands for no colour.
static const char *kind_of(const char *name) {
    static const char *const kinds[][2] = {
        {"text", "text"},         {"keyword", "keyword"},   {"string", "string"},
        {"comment", "comment"},   {"number", "number"},     {"function", "function"},
        {"type", "type"},         {"constant", "constant"}, {"punctuation", "punctuation"},
        {"variable", "text"},     {"property", "text"},     {"embedded", "text"},
        {"escape", "string"},     {"character", "string"},  {"float", "number"},
        {"boolean", "constant"},  {"constructor", "type"},  {"tag", "type"},
        {"delimiter", "punctuation"},
    };
    size_t length = strcspn(name, ".");

    for (size_t i = 0; i < sizeof kinds / sizeof *kinds; i++) {
        if (strlen(kinds[i][0]) == length && strncmp(kinds[i][0], name, length) == 0) {
            return kinds[i][1];
        }
    }

    return NULL;
}

static const char *string_of(const TSQuery *rules, uint32_t id) {
    uint32_t length;

    return ts_query_string_value_for_id(rules, id, &length);
}

static bool conditions_hold(const TSQuery *rules, const TSQueryMatch *match, size_t base) {
    uint32_t count;
    const TSQueryPredicateStep *steps = ts_query_predicates_for_pattern(rules, match->pattern_index, &count);

    for (uint32_t i = 0; i < count; i++) {
        const char *name = string_of(rules, steps[i].value_id);
        uint32_t first = i;

        while (steps[i].type != TSQueryPredicateStepTypeDone) {
            i++;
        }

        if (name[strlen(name) - 1] != '?') {
            continue;
        }

        bool negated = strncmp(name, "not-", 4) == 0;
        name += negated ? 4 : 0;

        if (strcmp(name, "eq?") != 0 && strcmp(name, "any-of?") != 0) {
            return false; // Swan can't check it, so its rule must not colour anything.
        }

        for (uint16_t j = 0; j < match->capture_count; j++) {
            if (match->captures[j].index != steps[first + 1].value_id) {
                continue;
            }

            const char *start = text + base + ts_node_start_byte(match->captures[j].node);
            size_t length = ts_node_end_byte(match->captures[j].node) - ts_node_start_byte(match->captures[j].node);
            bool same = false;

            for (uint32_t k = first + 2; k < i; k++) {
                const char *wanted = string_of(rules, steps[k].value_id);
                same = same || (strlen(wanted) == length && memcmp(wanted, start, length) == 0);
            }

            if (same == negated) {
                return false;
            }
        }
    }

    return true;
}

static void paint(size_t start, size_t end, int depth, uint32_t rule, const char *kind) {
    static size_t capacity;

    if (paint_count == capacity) {
        capacity = capacity ? capacity * 2 : 4096;
        paints = realloc(paints, capacity * sizeof *paints);
    }

    paints[paint_count++] = (Paint){start, end, depth, rule, kind};
}

static bool is_upper(const char *name, size_t length) {
    for (size_t i = 0; i < length; i++) {
        bool letter = name[i] >= 'A' && name[i] <= 'Z';

        if (!letter && (i == 0 || (name[i] != '_' && !(name[i] >= '0' && name[i] <= '9')))) {
            return false;
        }
    }

    return length > 0;
}

static void color(Language *language, size_t start, size_t end, int depth, const TSNode *around) {
    TSParser *parser = ts_parser_new();
    ts_parser_set_language(parser, language->grammar);
    uint32_t children = around ? ts_node_named_child_count(*around) : 0;
    TSPoint origin = around ? ts_node_start_point(*around) : (TSPoint){0};

    // What is in a node of code isn't code, such as the > in front of each line of a quotation.
    if (children > 0) {
        TSRange *ranges = calloc(children + 1, sizeof *ranges);
        uint32_t base = ts_node_start_byte(*around);
        uint32_t count = 0;
        TSRange range = {0};

        for (uint32_t i = 0; i <= children; i++) {
            TSNode child = i < children ? ts_node_named_child(*around, i) : *around;
            TSPoint point = i < children ? ts_node_start_point(child) : ts_node_end_point(child);
            range.end_byte = (i < children ? ts_node_start_byte(child) : ts_node_end_byte(child)) - base;
            range.end_point = (TSPoint){point.row - origin.row, point.row == origin.row ? point.column - origin.column : point.column};

            if (range.end_byte > range.start_byte) {
                ranges[count++] = range;
            }

            point = ts_node_end_point(child);
            range.start_byte = ts_node_end_byte(child) - base;
            range.start_point = (TSPoint){point.row - origin.row, point.row == origin.row ? point.column - origin.column : point.column};
        }

        ts_parser_set_included_ranges(parser, ranges, count);
        free(ranges);
    }

    TSTree *tree = ts_parser_parse_string(parser, NULL, text + start, (uint32_t)(end - start));
    TSQueryCursor *cursor = ts_query_cursor_new();
    TSQueryMatch match;
    ts_query_cursor_exec(cursor, language->rules, ts_tree_root_node(tree));

    while (ts_query_cursor_next_match(cursor, &match)) {
        if (!conditions_hold(language->rules, &match, start)) {
            continue;
        }

        for (uint16_t i = 0; i < match.capture_count; i++) {
            TSNode node = match.captures[i].node;
            uint32_t length;
            const char *name = ts_query_capture_name_for_id(language->rules, match.captures[i].index, &length);
            size_t from = start + ts_node_start_byte(node);
            size_t to = start + ts_node_end_byte(node);
            const char *kind = kind_of(name);

            if (strcmp(name, "constant_if_uppercase") == 0) {
                kind = is_upper(text + from, to - from) ? "constant" : NULL;
            } else if (strcmp(name, "type_if_capitalized") == 0) {
                kind = to > from && text[from] >= 'A' && text[from] <= 'Z' ? "type" : NULL;
            } else if (strncmp(name, "code", 4) == 0 && (!name[4] || name[4] == '.')) {
                Language *inside = name[4] ? find(name + 5, strlen(name + 5)) : language;

                for (uint16_t j = 0; !name[4] && j < match.capture_count; j++) {
                    const char *other = ts_query_capture_name_for_id(language->rules, match.captures[j].index, &length);
                    TSNode called = match.captures[j].node;

                    if (strcmp(other, "language") == 0) {
                        inside = find(text + start + ts_node_start_byte(called),
                                      ts_node_end_byte(called) - ts_node_start_byte(called));
                    }
                }

                if (inside && to > from && depth < 3) {
                    color(inside, from, to, depth + 1, &node);
                }

                continue;
            }

            if (kind) {
                paint(from, to, depth, match.pattern_index, kind);
            }
        }
    }

    ts_query_cursor_delete(cursor);
    ts_tree_delete(tree);
    ts_parser_delete(parser);
}

// The one inside comes last, so that it is painted over the one around it.
static int by_order(const void *a, const void *b) {
    const Paint *x = a;
    const Paint *y = b;

    return x->start != y->start ? (x->start < y->start ? -1 : 1)
           : x->end != y->end   ? (x->end > y->end ? -1 : 1)
           : x->depth != y->depth ? x->depth - y->depth
                                  : (x->rule > y->rule) - (x->rule < y->rule);
}

int main(int count, char **arguments) {
    text = read_file(arguments[1], &text_length);

    for (int i = 3; i + 3 < count && language_count < 64; i += 4) {
        languages[language_count++] =
            (Language){arguments[i], arguments[i + 1], arguments[i + 2], arguments[i + 3], NULL, NULL};
    }

    Language *language = find(arguments[2], strlen(arguments[2]));

    if (!language) {
        printf("{\"error\":\"the grammar or the rules of %s can't be loaded\"}\n", arguments[2]);
        return 0;
    }

    color(language, 0, text_length, 0, NULL);
    qsort(paints, paint_count, sizeof *paints, by_order);
    const char **kinds = malloc((text_length + 1) * sizeof *kinds);

    for (size_t i = 0; i < text_length; i++) {
        kinds[i] = "text";
    }

    for (size_t i = 0; i < paint_count; i++) {
        for (size_t j = paints[i].start; j < paints[i].end; j++) {
            kinds[j] = paints[i].kind;
        }
    }

    printf("{\"error\":null,\"kinds\":[");
    size_t start = 0;

    for (size_t i = 1; i <= text_length; i++) {
        if (i == text_length || strcmp(kinds[i], kinds[start]) != 0) {
            printf("%s[%zu,%zu,\"%s\"]", start ? "," : "", start, i, kinds[start]);
            start = i;
        }
    }

    printf("]}\n");
}
