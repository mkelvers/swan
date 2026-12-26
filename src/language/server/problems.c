#include "problems.h"

#include "editor/text/allocate.h"
#include "paths.h"
#include "protocol.h"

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
    if (path && server->edited.path && strcmp(path, server->edited.path) == 0) {
        return &server->edited;
    }

    return path && server->shown.path && strcmp(path, server->shown.path) == 0 ? &server->shown : NULL;
}

void read_problems(Server *server, yyjson_val *parameters) {
    char *path = path_in(yyjson_get_str(yyjson_obj_get(parameters, "uri")));
    Document *document = find_document(server, path);
    yyjson_val *version = yyjson_obj_get(parameters, "version");
    free(path);

    // The places are those of an older text, and newer ones are on their way.
    if (!document || (yyjson_is_int(version) && yyjson_get_sint(version) != document->version)) {
        return;
    }

    clear_problems(document);
    yyjson_val *list = yyjson_obj_get(parameters, "diagnostics");
    document->problems = allocate(yyjson_arr_size(list) * sizeof *document->problems);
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
                           .message = duplicate(message)};
        problem.severity = severity >= PROBLEM_ERROR && severity <= PROBLEM_HINT ? (Severity)severity : PROBLEM_ERROR;
        problem.end = problem.end < problem.start ? problem.start : problem.end;
        document->problems[document->problem_count++] = problem;
    }

    qsort(document->problems, document->problem_count, sizeof *document->problems, by_start);
    platform_redraw();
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
    const Document *document = server ? find_document(server, path) : NULL;
    *count = document ? document->problem_count : 0;

    return document ? document->problems : NULL;
}
