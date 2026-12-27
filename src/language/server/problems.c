#include "problems.h"

#include "editor/text/allocate.h"
#include "paths.h"
#include "protocol.h"
#include "references.h"

#include <string.h>

void clear_problems(Document *document) {
    for (size_t i = 0; i < document->problem_count; i++) {
        free(document->problems[i].message);
    }

    free(document->problems);
    document->problems = NULL;
    document->problem_count = 0;
}

static int by_start(const void *a, const void *b) {
    const Problem *x = a;
    const Problem *y = b;

    if (x->start != y->start) {
        return x->start < y->start ? -1 : 1;
    }

    return (int)x->severity - (int)y->severity;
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

// The same problem can come from both, and stays for as long as one of them has it.
static bool add_source(Document *document, Problem problem) {
    for (size_t i = 0; i < document->problem_count; i++) {
        Problem *other = &document->problems[i];

        if (!(other->sources & problem.sources) && other->start == problem.start && other->end == problem.end &&
            strcmp(other->message, problem.message) == 0) {
            other->sources |= problem.sources;
            return true;
        }
    }

    return false;
}

static void use_problems(Document *document, yyjson_val *list, unsigned source) {
    forget_from(document, source);
    size_t most = document->problem_count + yyjson_arr_size(list);
    document->problems = reallocate(document->problems, most * sizeof *document->problems);
    yyjson_arr_iter items = yyjson_arr_iter_with(list);

    for (yyjson_val *item; (item = yyjson_arr_iter_next(&items));) {
        const char *message = yyjson_get_str(yyjson_obj_get(item, "message"));
        yyjson_val *range = yyjson_obj_get(item, "range");
        int severity = yyjson_get_int(yyjson_obj_get(item, "severity"));

        if (!message || !range) {
            continue;
        }

        Problem problem = {.start = read_position(document->text, yyjson_obj_get(range, "start")),
                           .end = read_position(document->text, yyjson_obj_get(range, "end")),
                           .severity = PROBLEM_ERROR,
                           .message = duplicate(message),
                           .sources = source};
        problem.severity = severity >= PROBLEM_ERROR && severity <= PROBLEM_HINT ? (Severity)severity : PROBLEM_ERROR;
        problem.end = problem.end < problem.start ? problem.start : problem.end;

        if (add_source(document, problem)) {
            free(problem.message);
        } else {
            document->problems[document->problem_count++] = problem;
        }
    }

    qsort(document->problems, document->problem_count, sizeof *document->problems, by_start);
    platform_redraw();
}

void read_problems(Server *server, yyjson_val *parameters) {
    char *path = path_in(yyjson_get_str(yyjson_obj_get(parameters, "uri")));
    Document *document = find_document(server, path);
    yyjson_val *version = yyjson_obj_get(parameters, "version");
    file_was_read(server, path);
    free(path);

    // The places are those of an older text, and newer ones are on their way.
    if (!document || (yyjson_is_int(version) && yyjson_get_sint(version) != document->version)) {
        return;
    }

    use_problems(document, yyjson_obj_get(parameters, "diagnostics"), PROBLEM_TOLD);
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

void read_pulled(Server *server, yyjson_val *message) {
    enum { TRY_LIMIT = 3 };
    yyjson_val *result = yyjson_obj_get(message, "result");
    server->pull_request = 0;

    if (yyjson_equals_str(yyjson_obj_get(result, "kind"), "full")) {
        server->pull_tries = 0;

        if (server->pulled_version == server->edited.version) {
            use_problems(&server->edited, yyjson_obj_get(result, "items"), PROBLEM_ASKED);
        }
    } else if (yyjson_obj_get(message, "error") && server->pull_tries < TRY_LIMIT) {
        // A server that is still reading the project may give up on the question.
        server->pull_tries++;
        server->pull_again = true;
    }

    if (server->pull_again) {
        ask_problems(server);
    }
}

void forget_pull(Server *server) {
    server->pull_request = 0;
    server->pull_tries = 0;
    server->pull_again = false;
}

void move_problems(Document *document, Change change) {
    size_t kept = 0;

    for (size_t i = 0; i < document->problem_count; i++) {
        Problem problem = document->problems[i];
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
            document->problems[kept++] = problem;
        }
    }

    document->problem_count = kept;
}

const Problem *server_problems(Server *server, const char *path, size_t *count) {
    const Document *document = find_document(server, path);
    *count = document ? document->problem_count : 0;

    return document ? document->problems : NULL;
}
