#include "problems.h"

#include "editor/text/allocate.h"
#include "paths.h"
#include "protocol.h"
#include "search.h"

#include <string.h>

enum { PLACED_AT_ONCE = 200 };

struct ProblemsJob {
    Document *document; // NULL once it doesn't wait for them any more.
    yyjson_doc *message;
    yyjson_val *list;
    Buffer *text;
    unsigned source;
    Problem *problems;
    size_t count;
    Change *changes; // Those of the document since then.
    size_t change_count;
};

static void free_problems(Problem *problems, size_t count) {
    for (size_t i = 0; i < count; i++) {
        free(problems[i].message);
    }

    free(problems);
}

static ProblemsJob **job_of(Document *document, unsigned source) {
    return &document->problem_jobs[source == PROBLEM_ASKED];
}

static void forget_job(Document *document, unsigned source) {
    ProblemsJob **job = job_of(document, source);

    if (*job) {
        (*job)->document = NULL;
        *job = NULL;
    }
}

void clear_problems(Document *document) {
    forget_job(document, PROBLEM_TOLD);
    forget_job(document, PROBLEM_ASKED);
    free_problems(document->problems, document->problem_count);
    document->problems = NULL;
    document->problem_count = 0;
}

static int by_text(const void *a, const void *b) {
    const Problem *x = a;
    const Problem *y = b;

    if (x->start != y->start) {
        return x->start < y->start ? -1 : 1;
    }

    if (x->end != y->end) {
        return x->end < y->end ? -1 : 1;
    }

    return strcmp(x->message, y->message);
}

static int by_severity(const void *a, const void *b) {
    const Problem *x = a;
    const Problem *y = b;
    bool together = x->start == y->start && x->severity != y->severity;

    return together ? (int)x->severity - (int)y->severity : by_text(a, b);
}

Document *find_document(Server *server, const char *path) {
    bool open = server && path && server->edited.path && strcmp(path, server->edited.path) == 0;

    return open ? &server->edited : NULL;
}

static void forget_from(Document *document, unsigned source) {
    size_t kept = 0;

    for (size_t i = 0; i < document->problem_count; i++) {
        Problem problem = document->problems[i];
        problem.sources &= ~source;

        if (problem.sources) {
            document->problems[kept++] = problem;
        } else {
            free(problem.message);
        }
    }

    document->problem_count = kept;
}

static void put_in_order(Problem *problems, size_t count, int (*order)(const void *, const void *)) {
    for (size_t i = 1; i < count; i++) {
        if (order(&problems[i - 1], &problems[i]) > 0) {
            qsort(problems, count, sizeof *problems, order);
            return;
        }
    }
}

static Problem *place_problems(const Buffer *text, yyjson_val *list, unsigned source, size_t *count) {
    size_t range_count;
    RangedItem *ranges = read_ranges(list, &range_count);
    Problem *problems = allocate(range_count * sizeof *problems);
    *count = 0;

    for (size_t i = 0; i < range_count; i++) {
        const char *message = yyjson_get_str(yyjson_obj_get(ranges[i].item, "message"));
        int severity = yyjson_get_int(yyjson_obj_get(ranges[i].item, "severity"));

        if (!message) {
            continue;
        }

        Problem problem = {.start = position_offset(text, ranges[i].start),
                           .end = position_offset(text, ranges[i].end),
                           .severity = PROBLEM_ERROR,
                           .message = duplicate(message),
                           .sources = source};
        problem.severity = severity >= PROBLEM_ERROR && severity <= PROBLEM_HINT ? (Severity)severity : PROBLEM_ERROR;
        problem.end = problem.end < problem.start ? problem.start : problem.end;
        problems[(*count)++] = problem;
    }

    free(ranges);
    put_in_order(problems, *count, by_text);

    return problems;
}

// Takes them. The same problem can come from both sources, and stays for as long as one of them has it. Which one comes
// first is chance, so the worse severity counts.
static void use_problems(Document *document, Problem *found, size_t found_count, unsigned source) {
    forget_from(document, source);
    // An edit can bring them to the same place in another order.
    put_in_order(document->problems, document->problem_count, by_text);
    put_in_order(found, found_count, by_text);
    Problem *others = document->problems;
    size_t other_count = document->problem_count;
    Problem *all = allocate((other_count + found_count) * sizeof *all);
    size_t count = 0;

    for (size_t i = 0, j = 0; i < other_count || j < found_count;) {
        int order = i == other_count ? 1 : j == found_count ? -1 : by_text(&others[i], &found[j]);
        all[count] = order <= 0 ? others[i++] : found[j++];

        if (order == 0) {
            Problem same = found[j++];
            all[count].sources |= source;
            all[count].severity = same.severity < all[count].severity ? same.severity : all[count].severity;
            free(same.message);
        }

        count++;
    }

    free(others);
    free(found);
    put_in_order(all, count, by_severity);
    document->problems = all;
    document->problem_count = count;
    platform_redraw();
}

static size_t move_all(Problem *problems, size_t count, Change change) {
    size_t kept = 0;

    for (size_t i = 0; i < count; i++) {
        Problem problem = problems[i];
        bool visible = problem.end > problem.start;

        if (problem.start >= change.old_end) {
            problem.start = problem.start - change.old_end + change.new_end;
        } else if (problem.start > change.start) {
            problem.start = change.new_end;
        }

        if (problem.end >= change.old_end && problem.end > change.start) {
            problem.end = problem.end - change.old_end + change.new_end;
        } else if (problem.end > change.start) {
            problem.end = change.start;
        }

        problem.end = problem.end < problem.start ? problem.start : problem.end;

        if (visible && problem.end == problem.start) {
            free(problem.message);
        } else {
            problems[kept++] = problem;
        }
    }

    return kept;
}

void move_problems(Document *document, Change change) {
    document->problem_count = move_all(document->problems, document->problem_count, change);

    for (size_t i = 0; i < 2; i++) {
        ProblemsJob *job = document->problem_jobs[i];

        if (job) {
            job->changes = reallocate(job->changes, (job->change_count + 1) * sizeof *job->changes);
            job->changes[job->change_count++] = change;
        }
    }
}

static void read_many(void *context) {
    ProblemsJob *job = context;
    job->problems = place_problems(job->text, job->list, job->source, &job->count);
    yyjson_doc_free(job->message);
}

static void many_read(void *context) {
    ProblemsJob *job = context;
    Document *document = job->document;

    if (document) {
        *job_of(document, job->source) = NULL;

        for (size_t i = 0; i < job->change_count; i++) {
            job->count = move_all(job->problems, job->count, job->changes[i]);
        }

        use_problems(document, job->problems, job->count, job->source);
    } else {
        free_problems(job->problems, job->count);
    }

    buffer_free(job->text);
    free(job->changes);
    free(job);
}

// Returns true if it keeps the message.
static bool read_list(Document *document, yyjson_doc *message, yyjson_val *list, unsigned source) {
    forget_job(document, source);

    if (yyjson_arr_size(list) <= PLACED_AT_ONCE) {
        size_t count;
        Problem *problems = place_problems(document->text, list, source, &count);
        use_problems(document, problems, count, source);
        return false;
    }

    ProblemsJob *job = allocate(sizeof *job);
    *job = (ProblemsJob){.document = document, .message = message, .list = list, .source = source};
    job->text = buffer_copy(document->text);
    *job_of(document, source) = job;
    platform_background(read_many, many_read, job);

    return true;
}

bool read_problems(Server *server, yyjson_doc *message) {
    yyjson_val *parameters = yyjson_obj_get(yyjson_doc_get_root(message), "params");
    char *path = path_in(yyjson_get_str(yyjson_obj_get(parameters, "uri")));
    Document *document = find_document(server, path);
    yyjson_val *version = yyjson_obj_get(parameters, "version");
    file_was_read(server, path);
    free(path);

    // The places are those of an older text, and newer ones are on their way.
    if (!document || (yyjson_is_int(version) && yyjson_get_sint(version) != document->version)) {
        return false;
    }

    return read_list(document, message, yyjson_obj_get(parameters, "diagnostics"), PROBLEM_TOLD);
}

void ask_problems(Server *server) {
    if (!server->ready || !server->pulls || !server->edited.path) {
        return;
    }

    if (server->pull_request) {
        server->pull_again = true;
        return;
    }

    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    yyjson_mut_doc *message = new_document_call(&server->edited, "textDocument/diagnostic", &parameters, &document);
    server->pulled_version = server->edited.version;
    server->pull_again = false;
    server->pull_request = send_request(server, message);
}

bool read_pulled(Server *server, yyjson_doc *answer) {
    enum { TRY_LIMIT = 3 };
    yyjson_val *message = yyjson_doc_get_root(answer);
    yyjson_val *result = yyjson_obj_get(message, "result");
    bool kept = false;
    server->pull_request = 0;

    if (yyjson_equals_str(yyjson_obj_get(result, "kind"), "full")) {
        server->pull_tries = 0;

        if (server->pulled_version == server->edited.version) {
            kept = read_list(&server->edited, answer, yyjson_obj_get(result, "items"), PROBLEM_ASKED);
        }
    } else if (yyjson_obj_get(message, "error") && server->pull_tries < TRY_LIMIT) {
        // A server that is still reading the project may give up on the question.
        server->pull_tries++;
        server->pull_again = true;
    }

    if (server->pull_again) {
        ask_problems(server);
    }

    return kept;
}

void forget_pull(Server *server) {
    server->pull_request = 0;
    server->pull_tries = 0;
    server->pull_again = false;
}

const Problem *server_problems(Server *server, const char *path, size_t *count) {
    const Document *document = find_document(server, path);
    *count = document ? document->problem_count : 0;

    return document ? document->problems : NULL;
}
