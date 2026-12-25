#include "syntax.h"

#include "languages.h"
#include "platform.h"
#include "text/allocate.h"

#include <math.h>
#include <stdatomic.h>
#include <string.h>
#include <tree_sitter/api.h>

#ifndef SYNTAX_LIMIT
#define SYNTAX_LIMIT ((size_t)64 * 1024 * 1024)
#endif

#define TRY_SECONDS 0.001
#define LARGE_TREE 10000
#ifndef BLOCK_BYTES
#define BLOCK_BYTES ((size_t)8 * 1024)
#endif

#define BLOCK_LINES 50
#define LONG_LINE_BYTES (BLOCK_BYTES / 2)

enum { BLOCK_LIMIT = 64, CONSTANT_IF_UPPERCASE = KIND_COUNT, TYPE_IF_CAPITALIZED, NO_KIND };

static const char *const kind_names[] = {
    [KIND_TEXT] = "text",
    [KIND_KEYWORD] = "keyword",
    [KIND_STRING] = "string",
    [KIND_COMMENT] = "comment",
    [KIND_NUMBER] = "number",
    [KIND_FUNCTION] = "function",
    [KIND_TYPE] = "type",
    [KIND_CONSTANT] = "constant",
    [KIND_PUNCTUATION] = "punctuation",
    [CONSTANT_IF_UPPERCASE] = "constant_if_uppercase",
    [TYPE_IF_CAPITALIZED] = "type_if_capitalized",
};

typedef struct {
    Syntax *syntax; // NULL once the file is closed.
    TSParser *parser;
    TSTree *previous;
    TSTree *result;
    Buffer *text;
    double deadline;
    atomic_bool cancelled;
    bool cut_short;
    size_t read_start;
    size_t read_end;
    char joined[4];
} Job;

typedef struct {
    size_t start;
    size_t end;
    unsigned char *kinds;
} Block;

typedef struct {
    size_t start;
    size_t end;
    uint32_t rule;
    int kind;
} Match;

struct Syntax {
    TSParser *parser;
    TSTree *tree;
    Buffer *text;
    Job *job;
    const Language *language;
    TSQueryCursor *cursor;
    Block blocks[BLOCK_LIMIT];
    size_t block_count;
    size_t latest_block;
    Match *matches;
    size_t match_capacity;
};

static const char *read_text(void *context, uint32_t offset, TSPoint position, uint32_t *length) {
    (void)position;
    Job *job = context;

    // Tree-sitter calls should_stop only between tokens, and one comment can fill the whole file.
    // Ending the text here is the only way out of it, and makes the result worthless. It must not
    // end when Tree-sitter goes back for a character that the last piece had only a part of.
    bool goes_back = offset >= job->read_start && offset < job->read_end;

    if (!goes_back && (atomic_load(&job->cancelled) || platform_time() >= job->deadline + TRY_SECONDS)) {
        job->cut_short = true;
        *length = 0;
        return "";
    }

    size_t available;
    const char *chunk = buffer_chunk(job->text, offset, &available);

    // Tree-sitter needs a whole character at once, but it may be split across pieces.
    if (available < sizeof job->joined) {
        available = buffer_read(job->text, offset, sizeof job->joined, job->joined);
        chunk = job->joined;
    }

    job->read_start = offset;
    job->read_end = offset + available;
    *length = (uint32_t)available;

    return chunk;
}

static bool should_stop(TSParseState *state) {
    Job *job = state->payload;

    return atomic_load(&job->cancelled) || platform_time() >= job->deadline;
}

static void run_job(void *context) {
    Job *job = context;
    job->cut_short = false;
    job->result = ts_parser_parse_with_options(job->parser, job->previous,
                                               (TSInput){job, read_text, TSInputEncodingUTF8, NULL},
                                               (TSParseOptions){job, should_stop});

    if (job->cut_short) {
        ts_tree_delete(job->result);
        job->result = NULL;
    }

    // Unfinished work can be as large as a tree, so it is freed here and not on the main thread.
    if (job->cut_short || (!job->result && atomic_load(&job->cancelled))) {
        ts_parser_reset(job->parser);
    }
}

static void delete_in_background(void *tree) {
    ts_tree_delete(tree);
}

static void nothing_to_do(void *tree) {
    (void)tree;
}

// Freeing the tree of a large file can take a quarter of a second.
static void delete_tree(TSTree *tree) {
    if (tree && ts_node_descendant_count(ts_tree_root_node(tree)) > LARGE_TREE) {
        platform_background(delete_in_background, nothing_to_do, tree);
    } else {
        ts_tree_delete(tree);
    }
}

static void free_job(Job *job) {
    delete_tree(job->previous);
    delete_tree(job->result);
    buffer_free(job->text);
    free(job);
}

static TSPoint point_at(const Buffer *text, size_t offset) {
    size_t line = buffer_line_at(text, offset);

    return (TSPoint){(uint32_t)line, (uint32_t)(offset - buffer_line_start(text, line))};
}

static bool move_tree(TSTree *tree, const Buffer *before, const Buffer *after) {
    Change change;

    if (!buffer_difference(before, after, &change)) {
        return false;
    }

    TSInputEdit edit = {
        .start_byte = (uint32_t)change.start,
        .old_end_byte = (uint32_t)change.old_end,
        .new_end_byte = (uint32_t)change.new_end,
        .start_point = point_at(before, change.start),
        .old_end_point = point_at(before, change.old_end),
        .new_end_point = point_at(after, change.new_end),
    };
    ts_tree_edit(tree, &edit);

    return true;
}

static void forget_blocks(Syntax *syntax) {
    for (size_t i = 0; i < syntax->block_count; i++) {
        free(syntax->blocks[i].kinds);
    }

    syntax->block_count = 0;
}

static void parse(Syntax *syntax);

static void job_done(void *context) {
    Job *job = context;
    Syntax *syntax = job->syntax;

    if (!syntax) {
        ts_parser_delete(job->parser);
        free_job(job);
        return;
    }

    syntax->job = NULL;
    bool finished = job->result;

    if (finished) {
        delete_tree(syntax->tree);
        syntax->tree = job->result;
        job->result = NULL;
        finished = !move_tree(syntax->tree, job->text, syntax->text);
        forget_blocks(syntax);
        platform_redraw();
    }

    free_job(job);

    if (!finished) {
        parse(syntax);
    }
}

static void parse(Syntax *syntax) {
    if (buffer_length(syntax->text) > SYNTAX_LIMIT) {
        delete_tree(syntax->tree);
        syntax->tree = NULL;
        forget_blocks(syntax);
        return;
    }

    Job *job = allocate(sizeof *job);
    *job = (Job){
        .syntax = syntax,
        .parser = syntax->parser,
        .previous = syntax->tree ? ts_tree_copy(syntax->tree) : NULL,
        .text = buffer_copy(syntax->text),
        .deadline = platform_time() + TRY_SECONDS,
    };
    syntax->job = job;
    run_job(job);

    if (job->result) {
        job_done(job);
        return;
    }

    job->deadline = (double)INFINITY;
    platform_background(run_job, job_done, job);
}

static bool supports(const TSLanguage *grammar) {
    TSParser *parser = ts_parser_new();
    bool supported = ts_parser_set_language(parser, grammar);
    ts_parser_delete(parser);

    return supported;
}

static TSQuery *compile_rules(const Language *language) {
    size_t length;
    char *text = language_read_rules(language, &length);

    if (!text) {
        return NULL;
    }

    uint32_t mistake = 0;
    TSQueryError error;
    TSQuery *rules = ts_query_new(language->grammar, text, (uint32_t)length, &mistake, &error);

    if (!rules) {
        size_t line = 1;

        for (size_t i = 0; i < mistake && i < length; i++) {
            line += text[i] == '\n';
        }

        char problem[80];
        snprintf(problem, sizeof problem, "highlights.scm has a mistake on line %zu.", line);
        language_report(language, problem);
    }

    free(text);

    return rules;
}

// The names that grammars use for the same kinds.
static const struct {
    const char *name;
    Kind kind;
} other_names[] = {
    {"variable", KIND_TEXT},
    {"property", KIND_TEXT},
    {"embedded", KIND_TEXT},
    {"escape", KIND_STRING},
    {"character", KIND_STRING},
    {"float", KIND_NUMBER},
    {"boolean", KIND_CONSTANT},
    {"constructor", KIND_TYPE},
    {"tag", KIND_TYPE},
    {"delimiter", KIND_PUNCTUATION},
};

static int kind_named(const char *name) {
    // A name such as function.method narrows down the one before the dot.
    size_t length = strcspn(name, ".");

    for (int kind = KIND_TEXT; kind < NO_KIND; kind++) {
        if (strncmp(name, kind_names[kind], length) == 0 && !kind_names[kind][length]) {
            return kind;
        }
    }

    for (size_t i = 0; i < sizeof other_names / sizeof *other_names; i++) {
        if (strncmp(name, other_names[i].name, length) == 0 && !other_names[i].name[length]) {
            return (int)other_names[i].kind;
        }
    }

    return NO_KIND;
}

static void find_kinds(Language *language) {
    uint32_t count = ts_query_capture_count(language->rules);
    language->kinds = allocate(count);

    for (uint32_t i = 0; i < count; i++) {
        uint32_t length;
        language->kinds[i] = (unsigned char)kind_named(ts_query_capture_name_for_id(language->rules, i, &length));
    }
}

// Tree-sitter leaves conditions such as #match? to Swan, which has none. Without its condition a rule would
// colour far too much, so it isn't used at all.
static void disable_conditional_rules(TSQuery *rules) {
    for (uint32_t i = 0; i < ts_query_pattern_count(rules); i++) {
        uint32_t count;
        const TSQueryPredicateStep *steps = ts_query_predicates_for_pattern(rules, i, &count);

        for (uint32_t j = 0; j < count; j++) {
            bool first = j == 0 || steps[j - 1].type == TSQueryPredicateStepTypeDone;

            if (first && steps[j].type == TSQueryPredicateStepTypeString) {
                uint32_t length;
                const char *name = ts_query_string_value_for_id(rules, steps[j].value_id, &length);

                if (length > 0 && name[length - 1] == '?') {
                    ts_query_disable_pattern(rules, i);
                    break;
                }
            }
        }
    }
}

// This takes a few milliseconds, so each language does it once.
static bool prepare(Language *language) {
    if (language->prepared || !language->installed) {
        return language->rules;
    }

    language->prepared = true;
    language->grammar = language_load_grammar(language);

    if (!language->grammar) {
        return false;
    }

    if (!supports(language->grammar)) {
        language_report(language, "The parser was made for another version of Tree-sitter.");
        return false;
    }

    language->rules = compile_rules(language);

    if (language->rules) {
        disable_conditional_rules(language->rules);
        find_kinds(language);
    }

    return language->rules;
}

Syntax *syntax_open(const char *path, const Buffer *text) {
    Language *language = path ? language_for(path) : NULL;

    if (!language || !prepare(language)) {
        return NULL;
    }

    Syntax *syntax = allocate(sizeof *syntax);
    *syntax = (Syntax){.language = language, .parser = ts_parser_new(), .text = buffer_copy(text)};
    ts_parser_set_language(syntax->parser, language->grammar);
    syntax->cursor = ts_query_cursor_new();
    parse(syntax);

    return syntax;
}

void syntax_close(Syntax *syntax) {
    if (!syntax) {
        return;
    }

    if (syntax->job) {
        syntax->job->syntax = NULL;
        atomic_store(&syntax->job->cancelled, true);
    } else {
        ts_parser_delete(syntax->parser);
    }

    delete_tree(syntax->tree);
    buffer_free(syntax->text);
    ts_query_cursor_delete(syntax->cursor);
    forget_blocks(syntax);
    free(syntax->matches);
    free(syntax);
}

void syntax_update(Syntax *syntax, const Buffer *text) {
    if (!syntax) {
        return;
    }

    if (syntax->tree) {
        move_tree(syntax->tree, syntax->text, text);
    }

    buffer_free(syntax->text);
    syntax->text = buffer_copy(text);
    forget_blocks(syntax);

    if (!syntax->job) {
        parse(syntax);
    } else if (buffer_length(text) > SYNTAX_LIMIT) {
        atomic_store(&syntax->job->cancelled, true);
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

    return (x->rule > y->rule) - (x->rule < y->rule);
}

static size_t find_matches(Syntax *syntax, size_t start, size_t end) {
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

static bool begins_line_comment(const Syntax *syntax, size_t offset) {
    const char *opening;

    for (int i = 0; (opening = language_setting(syntax->language, "line_comments", i)); i++) {
        char text[16];
        size_t length = strlen(opening);

        if (length > 0 && length <= sizeof text && buffer_read(syntax->text, offset, length, text) == length &&
            memcmp(text, opening, length) == 0) {
            return true;
        }
    }

    return false;
}

static bool in_string_or_comment(Syntax *syntax, size_t offset) {
    if (!syntax->tree || offset == 0 || offset > buffer_length(syntax->text)) {
        return false;
    }

    char around[3] = {0};
    buffer_read(syntax->text, offset - 1, 2, around);

    // An empty '' is an error in C, so no rule matches it while its character is still to be typed.
    if (language_has(syntax->language, "empty_strings", around)) {
        return true;
    }

    size_t count = find_matches(syntax, offset - 1, offset);
    bool inside = false;

    // The innermost one comes last and decides, because a string can have code in it, and code strings.
    for (size_t i = 0; i < count; i++) {
        Match match = syntax->matches[i];

        bool decides = match.kind == KIND_STRING || match.kind == KIND_COMMENT || match.kind == KIND_TEXT;

        if (match.start >= offset || !decides) {
            continue;
        }

        // Text typed right after a line comment still belongs to it, unless the comment includes the line break.
        bool to_line_end =
            match.kind == KIND_COMMENT && around[0] != '\n' && begins_line_comment(syntax, match.start);

        if (offset < match.end || (offset == match.end && to_line_end)) {
            inside = match.kind != KIND_TEXT;
        }
    }

    return inside;
}

// "${" in the settings means that a { typed after a $ begins code, even inside a string.
static bool opens_code(const Syntax *syntax, size_t offset, char open) {
    char text[] = {0, open, 0};

    return offset > 0 && buffer_read(syntax->text, offset - 1, 1, text) == 1 &&
           language_has(syntax->language, "code_in_strings", text);
}

bool syntax_may_pair(Syntax *syntax, size_t offset, char open) {
    if (!syntax) {
        return true;
    }

    return !language_has(syntax->language, "unpaired", (char[]){open, 0}) &&
           (opens_code(syntax, offset, open) || !in_string_or_comment(syntax, offset));
}
