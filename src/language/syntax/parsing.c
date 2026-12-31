#include "parsing.h"

#include "coloring.h"
#include "editor/text/allocate.h"
#include "platform/platform.h"

#define TRY_SECONDS 0.001
// Large files take well under a second, but some broken code takes minutes.
#define LIMIT_SECONDS 10.0
#define LIMIT_SECONDS_PER_MEGABYTE 1.0
#define LARGE_TREE 10000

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

    size_t skipped = job->hole_end - job->hole_start;
    size_t place = offset >= job->hole_end ? offset - skipped : offset;
    size_t available;
    const char *chunk = buffer_chunk(job->text, place, &available);

    // Tree-sitter needs a whole character at once, but it may be split across pieces.
    if (available < sizeof job->joined) {
        available = buffer_read(job->text, place, sizeof job->joined, job->joined);
        chunk = job->joined;
    }

    if (offset < job->hole_start && available > job->hole_start - offset) {
        available = job->hole_start - offset;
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

static void parse_job(Job *job) {
    job->cut_short = false;
    job->result = ts_parser_parse_with_options(job->parser, job->previous,
                                               (TSInput){job, read_text, TSInputEncodingUTF8, NULL},
                                               (TSParseOptions){job, should_stop});

    if (job->cut_short) {
        ts_tree_delete(job->result);
        job->result = NULL;
        ts_parser_reset(job->parser);
    }
}

// The old tree still has what was removed, so the text gets a hole there that the parser skips. What is left of it in
// the new tree is small enough to take out. A few grammars look at columns or at where a range begins, and broken code
// is weighed up with the hole in it, so this is only the first step.
static void parse_around_gap(Job *job, const Buffer *before, Change gap) {
    TSTree *previous = job->previous;
    TSPoint point = point_at(job->text, gap.new_end);
    TSPoint last = {UINT32_MAX, UINT32_MAX};
    job->hole_start = gap.new_end;
    job->hole_end = gap.new_end + gap.old_end - gap.start;
    uint32_t start = (uint32_t)job->hole_start;
    uint32_t end = (uint32_t)job->hole_end;
    TSRange ranges[] = {{{0, 0}, point, 0, start}, {point, last, end, UINT32_MAX}};
    ts_parser_set_included_ranges(job->parser, ranges, 2);
    job->previous = ts_tree_copy(previous);
    edit_tree(job->previous, before, job->text, (Change){gap.start, gap.start, gap.new_end});
    parse_job(job);
    ts_tree_delete(job->previous);
    job->previous = previous;

    if (job->result) {
        ts_tree_edit(job->result, &(TSInputEdit){start, end, start, point, point, point});
        delete_tree(previous);
        job->previous = job->result;
        job->result = NULL;
    } else {
        ts_parser_reset(job->parser);
        job->moves_from = buffer_copy(before);
    }

    job->hole_start = 0;
    job->hole_end = 0;
    ts_parser_set_included_ranges(job->parser, NULL, 0);
}

static void run_job(void *context) {
    Job *job = context;
    // Continuing would be faster, but Tree-sitter then recovers from broken code in another way.
    ts_parser_reset(job->parser);

    if (job->moves_from) {
        move_tree(job->previous, job->moves_from, job->text);
    }

    parse_job(job);
}

static void run_in_background(void *context) {
    Job *job = context;
    double megabytes = (double)buffer_length(job->text) / (1024 * 1024);
    job->deadline = platform_time() + LIMIT_SECONDS + LIMIT_SECONDS_PER_MEGABYTE * megabytes;
    run_job(job);

    // Unfinished work can be as large as a tree, so it is freed here and not on the main thread.
    if (!job->result) {
        ts_parser_reset(job->parser);
    }
}

static void delete_in_background(void *tree) {
    ts_tree_delete(tree);
}

static void nothing_to_do(void *tree) {
    (void)tree;
}

void delete_tree(TSTree *tree) {
    if (tree && ts_node_descendant_count(ts_tree_root_node(tree)) > LARGE_TREE) {
        platform_background(delete_in_background, nothing_to_do, tree);
    } else {
        ts_tree_delete(tree);
    }
}

static void free_job(Job *job) {
    delete_tree(job->previous);
    delete_tree(job->result);
    buffer_free(job->moves_from);
    buffer_free(job->text);
    free(job);
}

static void show_new_colors(Syntax *syntax) {
    for (Syntax *file = syntax; file; file = file->around) {
        forget_blocks(file);
    }

    platform_redraw();
}

static void job_done(void *context) {
    Job *job = context;
    Syntax *syntax = job->syntax;

    if (!syntax) {
        ts_parser_delete(job->parser);
        free_job(job);
        return;
    }

    syntax->job = NULL;
    Change change;
    bool again = atomic_load(&job->cancelled);

    if (!job->result) {
        // The same text would only reach the limit again, so the old colours stay until the next edit.
        again |= buffer_difference(job->text, newest_text(syntax), &change);
    } else {
        delete_tree(syntax->tree);
        syntax->tree = job->result;
        job->result = NULL;
        buffer_free(syntax->parsed);
        syntax->parsed = job->text;
        job->text = NULL;
        again = follow_text(syntax, syntax->parsed, newest_text(syntax));
        show_new_colors(syntax);
    }

    free_job(job);

    if (again) {
        start_parsing(syntax);
    }
}

void start_parsing(Syntax *syntax) {
    if (buffer_length(newest_text(syntax)) > SYNTAX_LIMIT) {
        delete_tree(syntax->tree);
        syntax->tree = NULL;
        follow_text(syntax, syntax->text, newest_text(syntax));
        buffer_free(syntax->parsed);
        syntax->parsed = NULL;
        forget_blocks(syntax);
        return;
    }

    Job *job = allocate(sizeof *job);
    *job = (Job){
        .syntax = syntax,
        .parser = syntax->parser,
        .previous = syntax->tree ? ts_tree_copy(syntax->tree) : NULL,
        .text = buffer_copy(newest_text(syntax)),
        .deadline = platform_time() + TRY_SECONDS,
    };
    syntax->job = job;

    if (syntax->newest) {
        parse_around_gap(job, syntax->text, syntax->gap);

        if (!job->moves_from) {
            delete_tree(syntax->tree);
            syntax->tree = ts_tree_copy(job->previous);
            follow_text(syntax, syntax->newest, syntax->newest);
            show_new_colors(syntax);
        }
    }

    if (!job->moves_from) {
        run_job(job);
    }

    if (job->result) {
        job_done(job);
        return;
    }

    platform_background(run_in_background, job_done, job);
}

void stop_parsing(Syntax *syntax) {
    if (syntax->job) {
        // It needs the parser until it ends.
        syntax->job->syntax = NULL;
        atomic_store(&syntax->job->cancelled, true);
        syntax->job = NULL;
        syntax->parser = NULL;
    }
}
