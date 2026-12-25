#include "syntax.h"

#include "languages.h"
#include "platform.h"
#include "text/allocate.h"

#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <tree_sitter/api.h>

#ifndef SYNTAX_LIMIT
#define SYNTAX_LIMIT ((size_t)64 * 1024 * 1024)
#endif

#define TRY_SECONDS 0.001
#define LARGE_TREE 10000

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

struct Syntax {
    TSParser *parser;
    TSTree *tree;
    Buffer *text;
    Job *job;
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

Syntax *syntax_open(const char *path, const Buffer *text) {
    const TSLanguage *language = path ? language_for(path) : NULL;

    if (!language) {
        return NULL;
    }

    Syntax *syntax = allocate(sizeof *syntax);
    *syntax = (Syntax){.parser = ts_parser_new(), .text = buffer_copy(text)};
    bool supported = ts_parser_set_language(syntax->parser, language);
    assert(supported);
    (void)supported;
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

    if (!syntax->job) {
        parse(syntax);
    } else if (buffer_length(text) > SYNTAX_LIMIT) {
        atomic_store(&syntax->job->cancelled, true);
    }
}
