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

typedef struct {
    char *id;
    char *method;
    double sent;
    uint64_t cause;
} Request;
typedef struct Program {
    PlatformProcess *real; // NULL once it is gone.
    void (*output)(void *, const char *, size_t);
    void (*ended)(void *);
    void *context;
    Inbox in;
    Inbox out;
    Request requests[REQUESTS];
    uint64_t cause;
    int number;
    pid_t pid;
    int progress;
    struct Program *next;
} Program;

static Program *programs;

static Program *program_of(PlatformProcess *real) {
    Program *program = programs;

    while (program && program->real != real) {
        program = program->next;
    }

    return program;
}

static void remember(Program *program, const char *id, const char *method) {
    for (size_t i = 0; i < REQUESTS; i++) {
        if (!program->requests[i].id) {
            program->requests[i] = (Request){duplicate(id), duplicate(method), now_ms(), cause};
            pending.requests++;
            return;
        }
    }
}

static Request answered(Program *program, const char *id) {
    for (size_t i = 0; i < REQUESTS; i++) {
        Request request = program->requests[i];

        if (request.id && strcmp(request.id, id) == 0) {
            program->requests[i] = (Request){0};
            pending.requests--;
            free(request.id);
            return request;
        }
    }

    return (Request){0};
}

static void forget_requests(Program *program) {
    for (size_t i = 0; i < REQUESTS; i++) {
        if (program->requests[i].id) {
            pending.requests--;
            free(program->requests[i].id);
            free(program->requests[i].method);
            program->requests[i] = (Request){0};
        }
    }

    pending.progress -= program->progress;
    program->progress = 0;
}

static void copy_field(Json *json, yyjson_val *from, const char *name, const char *as) {
    yyjson_val *value = yyjson_obj_get(from, name);

    if (value) {
        size_t length;
        char *text = yyjson_val_write(value, 0, &length);
        json_raw(json, as, text ? text : "null", text ? length : 4);
        free(text);
    }
}

// What a server says is trusted less than what Swan says, so a field can always be missing.
static uint64_t message_event(Program *program, const char *body, size_t length, bool sent) {
    yyjson_doc *document = yyjson_read(body, length, 0);
    yyjson_val *root = yyjson_doc_get_root(document);
    yyjson_val *parameters = yyjson_obj_get(root, "params");
    yyjson_val *error = yyjson_obj_get(root, "error");
    const char *method = yyjson_get_str(yyjson_obj_get(root, "method"));
    char *id = yyjson_val_write(yyjson_obj_get(root, "id"), 0, NULL);
    uint64_t before = cause;
    Request request = {0};

    if (id && method && sent) {
        remember(program, id, method);
    } else if (id && !method && !sent) {
        request = answered(program, id);
        cause = request.cause ? request.cause : cause;
    }

    // The answer to a question of our own.
    bool own = request.method && id[0] == '"';
    Event event = event_begin(own ? "server.answered" : sent ? "server.sent" : "server.received");
    json_number(&event.fields, "process", program->number);
    json_number(&event.fields, "bytes", (double)length);
    json_text(&event.fields, "method", method);
    copy_field(&event.fields, root, "id", "id");
    json_text(&event.fields, "answers", request.method);
    bool instant = !request.method;

    if (request.method) {
        event.began = request.sent;
    }

    if (!document) {
        event_failed(&event, "it isn't JSON");
    } else if (error) {
        const char *message = yyjson_get_str(yyjson_obj_get(error, "message"));
        event_failed(&event, message ? message : "an error without a message");
        event.code = "failed"; // The words are those of the server, whatever they sound like.
        copy_field(&event.fields, error, "code", "server_code");
    }

    if (method && strcmp(method, "textDocument/publishDiagnostics") == 0) {
        copy_field(&event.fields, parameters, "uri", "uri");
        json_number(&event.fields, "problems", (double)yyjson_arr_size(yyjson_obj_get(parameters, "diagnostics")));
    } else if (method && strcmp(method, "$/progress") == 0) {
        const char *kind = yyjson_get_str(yyjson_obj_get(yyjson_obj_get(parameters, "value"), "kind"));
        int step = kind && strcmp(kind, "begin") == 0 ? 1 : kind && strcmp(kind, "end") == 0 ? -1 : 0;
        program->progress += step;
        pending.progress += step;
        copy_field(&event.fields, parameters, "value", "progress");
    } else if (method && strncmp(method, "window/", 7) == 0) {
        copy_field(&event.fields, parameters, "message", "message");
    }

    if (own) {
        copy_field(&event.fields, root, "result", "result");
    } else if (records_text && document) {
        size_t written;
        char *text = yyjson_write(document, 0, &written);
        json_raw(&event.fields, "body", text, written);
        free(text);
    }

    event.instant = instant;
    uint64_t number = event_end(&event);
    cause = before;
    free(id);
    free(request.method);
    yyjson_doc_free(document);

    return number;
}

static void output(void *context, const char *bytes, size_t length) {
    Program *program = context;
    const char *body;
    size_t size;
    size_t given = 0;
    size_t old = program->in.length - program->in.start;
    inbox_add(&program->in, bytes, length);
    size_t first = program->in.start;
    Turn turn = turn_begin(program->cause);

    // Several messages can come at once. Swan gets each alone, so that what it leads to has the right cause.
    while (program->real && inbox_next(&program->in, &body, &size) == INBOX_MESSAGE) {
        cause = message_event(program, body, size, false);
        size_t end = program->in.start - first - old;
        program->output(program->context, bytes + given, end - given);
        given = end;
    }

    if (program->real && given < length) {
        cause = program->cause;
        program->output(program->context, bytes + given, length - given);
    }

    turn_end(turn, "server.received");
}

static void ended(void *context) {
    Program *program = context;
    forget_requests(program);
    Event event = event_begin("process.ended");
    json_number(&event.fields, "process", program->number);
    json_number(&event.fields, "pid", program->pid);
    add_end(&event); // It was collected just before.
    uint64_t number = event_now(&event);
    program->real = NULL;
    Turn turn = turn_begin(number);
    program->ended(program->context);
    turn_end(turn, "process.ended");
}

PlatformProcess *seen_platform_start(const char *const *arguments, const char *folder,
                                     void (*function)(void *, const char *, size_t), void (*after)(void *),
                                     void *context) {
    static int number;
    char path[2048];

    // The numbers go on after Swan was started again in the same home folder.
    do {
        snprintf(path, sizeof path, "%s/server-%d.errors", getenv("HOME"), ++number);
    } while (access(path, F_OK) == 0);

    Event event = event_begin("process.started");
    Program *program = allocate(sizeof *program);
    *program = (Program){.output = function, .ended = after, .context = context, .cause = cause, .number = number};
    child = (Child){0};
    errors = path;
    program->real = platform_start(arguments, folder, output, ended, program);
    errors = NULL;
    program->pid = child.pid;
    program->next = programs;
    programs = program;

    if (child.error) {
        event_errno(&event, child.error);
    }

    event_lost(&event, program->real || event.failed, "platform_start");
    json_number(&event.fields, "process", program->number);
    json_number(&event.fields, "pid", program->pid);
    add_arguments(&event.fields, arguments);
    json_text(&event.fields, "folder", folder);
    event_end(&event);

    return program->real;
}

typedef struct {
    Program *program;
    char *bytes;
    size_t length;
    uint64_t cause;
} Message;

static void say_later(void *context) {
    Message *message = context;
    Program *program = message->program;

    if (program->real && program->in.start < program->in.length) {
        platform_after(0.005, say_later, message); // The server is in the middle of one.
        return;
    }

    pending.jobs--;

    if (program->real) {
        uint64_t started = program->cause;
        program->cause = message->cause;
        output(program, message->bytes, message->length);
        program->cause = started;
    }

    free(message->bytes);
    free(message);
}

// The body is what goes between the braces.
static char *framed(const char *body, size_t *length) {
    size_t room = strlen(body) + 128;
    char *bytes = allocate(room);
    static const char start[] = "{\"jsonrpc\":\"2.0\",";
    *length = (size_t)snprintf(bytes, room, "Content-Length: %zu\r\n\r\n%s%s}", sizeof start + strlen(body), start, body);

    return bytes;
}

static void say(Program *program, const char *body) {
    Message *message = allocate(sizeof *message);
    message->program = program;
    message->cause = cause;
    message->bytes = framed(body, &message->length);
    pending.jobs++;
    platform_after(0, say_later, message);
}

typedef struct StandIn {
    char *method;
    char *answer; // NULL if the server answers by itself again.
    struct StandIn *next;
} StandIn;

static StandIn *stand_ins;

void answer_instead(const char *method, char *answer) {
    StandIn *stand_in = allocate(sizeof *stand_in);
    *stand_in = (StandIn){duplicate(method), answer, stand_ins};
    stand_ins = stand_in;
}

static bool answered_instead(Program *program, const char *body, size_t length) {
    yyjson_doc *document = stand_ins ? yyjson_read(body, length, 0) : NULL;
    yyjson_val *root = yyjson_doc_get_root(document);
    const char *method = yyjson_get_str(yyjson_obj_get(root, "method"));
    char *id = yyjson_val_write(yyjson_obj_get(root, "id"), 0, NULL);
    const StandIn *found = method && id ? stand_ins : NULL;

    while (found && strcmp(found->method, method) != 0) {
        found = found->next;
    }

    const char *answer = found ? found->answer : NULL;

    if (answer) {
        size_t room = strlen(answer) + strlen(id) + 16;
        char *reply = allocate(room);
        snprintf(reply, room, "\"id\":%s,%s", id, answer);
        say(program, reply);
        free(reply);
    }

    free(id);
    yyjson_doc_free(document);

    return answer;
}

// Swan sends each message as a whole.
void seen_platform_send(PlatformProcess *process, char *bytes, size_t length) {
    Program *program = program_of(process);
    Site from = seen_site;
    const char *body;
    size_t size;
    bool taken = false;
    inbox_add(&program->out, bytes, length);

    while (inbox_next(&program->out, &body, &size) == INBOX_MESSAGE) {
        seen_site = from;
        message_event(program, body, size, true);
        taken = answered_instead(program, body, size);
    }

    if (taken) {
        free(bytes);
    } else {
        platform_send(process, bytes, length);
    }
}

void seen_platform_stop(PlatformProcess *process) {
    Program *program = program_of(process);
    Event event = event_begin("process.stopped");
    json_number(&event.fields, "process", program->number);
    json_number(&event.fields, "pid", program->pid);
    event_now(&event);
    forget_requests(program);
    program->real = NULL;
    platform_stop(process);
}

int process_pid(PlatformProcess *process) {
    Program *program = program_of(process);

    return process && program ? program->pid : 0;
}

static char *with_method(const char *start, const char *method, yyjson_val *parameters) {
    char *text = yyjson_val_write(parameters, 0, NULL);
    size_t room = (text ? strlen(text) : 0) + strlen(start) + strlen(method) + 64;
    char *body = allocate(room);
    snprintf(body, room, "%s\"method\":\"%s\",\"params\":%s", start, method, text ? text : "null");
    free(text);

    return body;
}

void ask_server(PlatformProcess *process, const char *method, yyjson_val *parameters) {
    static int number;
    char start[64];
    size_t length;
    snprintf(start, sizeof start, "\"id\":\"debug-%d\",", ++number);
    char *body = with_method(start, method, parameters);
    char *message = framed(body, &length);
    seen_platform_send(process, message, length);
    free(body);
}

void server_says(PlatformProcess *process, const char *method, yyjson_val *parameters) {
    char *body = with_method("", method, parameters);
    say(program_of(process), body);
    free(body);
}
