#include "seam.h"

#include "editor/text/allocate.h"
#include "language/server/messages.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <string.h>
#include <unistd.h>

#include "children.h"
#undef posix_spawnp
#undef waitpid

// The last program that this thread started or collected.
typedef struct {
    pid_t pid;
    int error;
    int status;
} Child;

static _Thread_local Child child;
static _Thread_local const char *errors; // Where the next program writes its standard error, which Swan throws away.

int seen_spawn(pid_t *pid, const char *file, const posix_spawn_file_actions_t *actions, const posix_spawnattr_t *attributes,
               char *const arguments[], char *const environment[]) {
    if (errors) {
        posix_spawn_file_actions_addopen((posix_spawn_file_actions_t *)actions, STDERR_FILENO, errors, O_WRONLY | O_CREAT, 0600);
    }

    int error = posix_spawnp(pid, file, actions, attributes, arguments, environment);
    child = (Child){.pid = error ? 0 : *pid, .error = error};

    return error;
}

pid_t seen_wait(pid_t pid, int *status, int options) {
    int own;
    pid_t waited = waitpid(pid, &own, options);

    if (waited == pid) {
        child = (Child){.pid = pid, .status = own};

        if (status) {
            *status = own;
        }
    }

    return waited;
}

// Says how the last program ended, or that it never started.
static void add_end(Event *event) {
    if (child.error) {
        event_errno(event, child.error);
        return;
    }

    bool stopped = WIFSIGNALED(child.status);
    int number = stopped ? WTERMSIG(child.status) : WEXITSTATUS(child.status);
    json_number(&event->fields, stopped ? "signal" : "exit", number);

    if (number != 0) {
        char message[64];
        snprintf(message, sizeof message, stopped ? "signal %d stopped it" : "it exited with %d", number);
        event_failed(event, message);
    }
}

static void add_arguments(Json *json, const char *const *arguments) {
    json_open(json, "arguments", '[');

    for (size_t i = 0; arguments[i]; i++) {
        json_text(json, NULL, arguments[i]);
    }

    json_close(json, ']');
}

bool seen_platform_run(const char *const *arguments) {
    Event event = event_begin("program.run");
    child = (Child){0};
    bool ok = platform_run(arguments);
    add_end(&event);
    event_lost(&event, ok || event.failed, "platform_run");
    add_arguments(&event.fields, arguments);
    event_end(&event);

    return ok;
}

int seen_platform_filter(const char *const *arguments, const char *input, size_t length, char **output,
                         size_t *output_length) {
    Event event = event_begin("program.filter");
    child = (Child){0};
    int result = platform_filter(arguments, input, length, output, output_length);
    add_end(&event);
    event_lost(&event, result >= 0 || event.failed, "platform_filter");
    event.failed &= result != 1; // Git says no with it, as an answer.
    add_arguments(&event.fields, arguments);
    json_number(&event.fields, "input_bytes", (double)length);
    json_number(&event.fields, "output_bytes", (double)*output_length);
    event_end(&event);

    return result;
}

bool seen_platform_has_program(const char *name) {
    Event event = event_begin("program.look");
    bool found = platform_has_program(name);
    json_text(&event.fields, "name", name);
    json_flag(&event.fields, "found", found);
    event_end(&event);

    return found;
}

static void (*programs_found)(void);

static void found(void) {
    Event event = event_begin("program.path_found");
    json_text(&event.fields, "path", getenv("PATH"));
    uint64_t number = event_now(&event);
    Turn turn = turn_begin(number);
    programs_found();
    turn_end(turn, "program.path_found");
}

void seen_platform_find_programs(void (*function)(void)) {
    Event event = event_begin("program.find_path");
    programs_found = function;
    event_now(&event);
    platform_find_programs(found);
}

const char *seen_platform_name(void) {
    seen_site = (Site){0};

    return platform_name();
}

enum { REQUESTS = 1024 };
