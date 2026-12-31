#include "connection.h"

#include "ahead.h"
#include "completion.h"
#include "download.h"
#include "editor/text/allocate.h"
#include "options.h"
#include "paths.h"
#include "problems.h"
#include "protocol.h"
#include "questions.h"
#include "reading.h"
#include "references.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { ARGUMENT_LIMIT = 32, START_LIMIT = 3 };
// Anything larger is read in the background, as 60 MB takes 30 ms.
enum { READ_AT_ONCE = 256 * 1024 };

struct ReadingJob {
    Server *server; // NULL once it doesn't wait for the message any more.
    char *bytes;
    const char *body;
    size_t size;
    yyjson_doc *message;
};

static void add_abilities(yyjson_mut_doc *message, yyjson_mut_val *parameters, bool snippets) {
    yyjson_mut_val *abilities = yyjson_mut_obj_add_obj(message, parameters, "capabilities");
    yyjson_mut_val *window = yyjson_mut_obj_add_obj(message, abilities, "window");
    yyjson_mut_obj_add_bool(message, window, "workDoneProgress", true);
    yyjson_mut_val *workspace = yyjson_mut_obj_add_obj(message, abilities, "workspace");
    yyjson_mut_val *diagnostics = yyjson_mut_obj_add_obj(message, workspace, "diagnostics");
    yyjson_mut_obj_add_bool(message, diagnostics, "refreshSupport", true);
    yyjson_mut_val *document = yyjson_mut_obj_add_obj(message, abilities, "textDocument");
    yyjson_mut_val *synchronization = yyjson_mut_obj_add_obj(message, document, "synchronization");
    yyjson_mut_obj_add_bool(message, synchronization, "didSave", true);
    yyjson_mut_val *problems = yyjson_mut_obj_add_obj(message, document, "publishDiagnostics");
    yyjson_mut_obj_add_bool(message, problems, "versionSupport", true);
    yyjson_mut_val *suggestions = yyjson_mut_obj_add_obj(message, document, "completion");
    yyjson_mut_obj_add_bool(message, suggestions, "contextSupport", true);
    yyjson_mut_val *item = yyjson_mut_obj_add_obj(message, suggestions, "completionItem");
    yyjson_mut_obj_add_bool(message, item, "snippetSupport", snippets);
    yyjson_mut_val *description = yyjson_mut_obj_add_obj(message, document, "hover");
    yyjson_mut_val *formats = yyjson_mut_obj_add_arr(message, description, "contentFormat");
    yyjson_mut_arr_add_str(message, formats, "markdown");
    yyjson_mut_arr_add_str(message, formats, "plaintext");
    yyjson_mut_val *definition = yyjson_mut_obj_add_obj(message, document, "definition");
    yyjson_mut_obj_add_bool(message, definition, "linkSupport", false);
    yyjson_mut_obj_add_obj(message, document, "documentHighlight");
    yyjson_mut_obj_add_obj(message, document, "references");
    yyjson_mut_obj_add_obj(message, document, "diagnostic");
}

void send_initialize(Server *server, const ServerCommand *command) {
    yyjson_mut_val *parameters;
    yyjson_mut_doc *message = new_call("initialize", &parameters);
    char *root = uri_for(server->root);
    const char *name = strrchr(server->root, '/') + 1;
    yyjson_mut_obj_add_null(message, parameters, "processId");
    yyjson_mut_obj_add_str(message, yyjson_mut_obj_add_obj(message, parameters, "clientInfo"), "name", "Swan");
    yyjson_mut_obj_add_strcpy(message, parameters, "rootUri", root);
    yyjson_mut_val *folders = yyjson_mut_obj_add_arr(message, parameters, "workspaceFolders");
    yyjson_mut_val *folder = yyjson_mut_arr_add_obj(message, folders);
    yyjson_mut_obj_add_strcpy(message, folder, "uri", root);
    yyjson_mut_obj_add_str(message, folder, "name", *name ? name : server->root);
    add_abilities(message, parameters, language_server_wants_snippets(server->language));
    add_options(message, parameters, server->language, command, server->lone_file);
    server->initialize_request = send_request(server, message);
    free(root);
}

static void receive(void *context, const char *bytes, size_t length);
static void ended(void *context);

PlatformProcess *start_command(const Language *language, const ServerCommand *command, const char *folder,
                               void (*output)(void *context, const char *bytes, size_t length),
                               void (*stopped)(void *context), void *context) {
    const char *arguments[ARGUMENT_LIMIT + 1] = {command->program, command->script};
    int count = command->script ? 2 : 1;

    for (int i = 0; count < ARGUMENT_LIMIT && (arguments[count] = language_server_argument(language, i)); i++) {
        count++;
    }

    return platform_start(arguments, folder, output, stopped, context);
}

void start_program(Server *server) {
    ServerCommand command;
    ServerSource source;
    bool found = server_command(server->language, &command);
    server->starts++;
    server->process = found ? start_command(server->language, &command, server->root, receive, ended, server) : NULL;

    if (server->process) {
        send_initialize(server, &command);
    } else if (found || !language_server_source(server->language, &source)) {
        // A missing server that can be downloaded is no problem, because Swan installs it.
        char problem[ERROR_LIMIT];
        snprintf(problem, sizeof problem, "Couldn't start its language server, %s.", language_server(server->language));
        language_report(server->language, problem);
    }

    free_command(&command);
}

void forget_inbox(Server *server) {
    inbox_clear(&server->inbox);

    if (server->reading) {
        server->reading->server = NULL;
        server->reading = NULL;
    }
}

static void forget_program(Server *server) {
    forget_question(server);
    clear_suggestions(server);
    clear_problems(&server->edited);
    platform_redraw();

    if (server->suggested) {
        server->suggested();
    }

    server->process = NULL;
    server->ready = false;
    forget_answers(server);
    forget_references(server);
    forget_pull(server);
    forget_all_read(server);

    if (server->edited.path) {
        doubt_read(server, server->edited.path, (FileStamp){0});
    }

    server->reads_ahead = false;
    forget_ahead(server);
    server->index = INDEX_SILENT;
    forget_inbox(server);
}

static void ended(void *context) {
    Server *server = context;
    forget_program(server);
    bool again = server->starts < START_LIMIT;
    language_report(server->language, again ? "Its language server stopped. Starting it again."
                                            : "Its language server keeps stopping, so it stays off.");

    if (again) {
        start_program(server);
    }
}

// Some say true, and some describe what they can do.
static bool is_offered(yyjson_val *abilities, const char *name) {
    yyjson_val *ability = yyjson_obj_get(abilities, name);

    return yyjson_get_bool(ability) || yyjson_is_obj(ability);
}

static void initialized(Server *server, yyjson_val *result) {
    yyjson_val *abilities = yyjson_obj_get(result, "capabilities");

    if (!abilities) {
        language_report(server->language, "Its language server refused to start.");
        platform_stop(server->process);
        forget_program(server);
        return;
    }

    yyjson_val *sync = yyjson_obj_get(abilities, "textDocumentSync");
    yyjson_val *change = yyjson_is_obj(sync) ? yyjson_obj_get(sync, "change") : sync;
    yyjson_val *save = yyjson_obj_get(sync, "save");
    int kind = yyjson_get_int(change);
    server->sync = kind == SYNC_FULL || kind == SYNC_CHANGES ? (Sync)kind : SYNC_NONE;
    server->wants_saves = yyjson_get_bool(save) || yyjson_is_obj(save);
    yyjson_val *suggestions = yyjson_obj_get(abilities, "completionProvider");
    yyjson_arr_iter triggers = yyjson_arr_iter_with(yyjson_obj_get(suggestions, "triggerCharacters"));
    server->suggests = yyjson_is_obj(suggestions);
    size_t length = 0;

    for (yyjson_val *trigger; (trigger = yyjson_arr_iter_next(&triggers)) && length + 1 < sizeof server->triggers;) {
        if (yyjson_get_len(trigger) == 1) {
            server->triggers[length++] = *yyjson_get_str(trigger);
        }
    }

    server->triggers[length] = 0;
    server->describes = is_offered(abilities, "hoverProvider");
    server->defines = is_offered(abilities, "definitionProvider");
    server->finds_uses = is_offered(abilities, "documentHighlightProvider");
    server->finds_references = is_offered(abilities, "referencesProvider");
    server->pulls = is_offered(abilities, "diagnosticProvider");
    yyjson_mut_val *parameters;
    send_message(server, new_call("initialized", &parameters));
    server->ready = true;

    if (server->edited.path) {
        send_opened(server, &server->edited);
        ask_problems(server);
        ask_waiting(server);
    }

    send_ahead(server);
}

// A server may wait for its answer, so every question gets one.
static void answer(Server *server, const char *method, yyjson_val *id, yyjson_val *parameters) {
    yyjson_mut_doc *message = new_message();
    yyjson_mut_val *root = yyjson_mut_doc_get_root(message);
    yyjson_mut_obj_add_val(message, root, "id", yyjson_val_mut_copy(message, id));

    if (strcmp(method, "workspace/configuration") == 0) {
        yyjson_mut_val *settings = yyjson_mut_obj_add_arr(message, root, "result");
        size_t count = yyjson_arr_size(yyjson_obj_get(parameters, "items"));

        for (size_t i = 0; i < count; i++) {
            yyjson_mut_arr_add_null(message, settings);
        }
    } else if (strcmp(method, "client/registerCapability") == 0 ||
               strcmp(method, "client/unregisterCapability") == 0 ||
               strcmp(method, "workspace/diagnostic/refresh") == 0 ||
               strcmp(method, "window/workDoneProgress/create") == 0) {
        yyjson_mut_obj_add_null(message, root, "result");
    } else {
        yyjson_mut_val *error = yyjson_mut_obj_add_obj(message, root, "error");
        yyjson_mut_obj_add_int(message, error, "code", -32601);
        yyjson_mut_obj_add_str(message, error, "message", "Swan doesn't support this.");
    }

    send_message(server, message);
}

// Returns true if it keeps the message.
static bool handle(Server *server, yyjson_doc *document) {
    yyjson_val *message = yyjson_doc_get_root(document);
    const char *method = yyjson_get_str(yyjson_obj_get(message, "method"));
    yyjson_val *id = yyjson_obj_get(message, "id");
    yyjson_val *parameters = yyjson_obj_get(message, "params");
    yyjson_val *result = yyjson_obj_get(message, "result");

    if (method && id) {
        answer(server, method, id, parameters);

        if (strcmp(method, "window/workDoneProgress/create") == 0) {
            read_progress(server, parameters);
        }

        if (strcmp(method, "workspace/diagnostic/refresh") == 0) {
            ask_problems(server);
        }

        return false;
    }

    if (method) {
        if (strcmp(method, "textDocument/publishDiagnostics") == 0) {
            return read_problems(server, document);
        } else if (strcmp(method, "$/progress") == 0) {
            read_progress(server, parameters);
        }

        return false;
    }

    int request = yyjson_is_int(id) ? yyjson_get_int(id) : 0;

    if (request == 0) {
        return false;
    }

    if (request == server->initialize_request) {
        server->initialize_request = 0;
        initialized(server, result);
    } else if (request == server->ahead_request) {
        begin_ahead(server);
    } else if (request == server->pull_request) {
        return read_pulled(server, document);
    } else if (request == server->suggest_request) {
        read_suggestions(server, document);
        return true;
    } else if (request == server->describe_request) {
        read_description(server, result);
    } else if (request == server->define.request) {
        read_definition(server, &server->define, result);
    } else if (request == server->link.request) {
        read_definition(server, &server->link, result);
    } else if (request == server->uses_request) {
        read_uses(server, result);
    } else {
        return read_references(server, request, document);
    }

    return false;
}

static void read_message(void *context) {
    ReadingJob *job = context;
    job->message = yyjson_read(job->body, job->size, 0);
    free(job->bytes);
}

static void message_read(void *context);

// Also returns false while a large one is read in the background. The message is NULL if it isn't JSON.
static bool next_message(Server *server, yyjson_doc **message) {
    const char *body;
    size_t size;

    if (!server->process || server->reading) {
        return false;
    }

    switch (inbox_next(&server->inbox, &body, &size)) {
        case INBOX_WAITING:
            return false;
        case INBOX_BROKEN:
            language_report(server->language, "Its language server wrote something that isn't a message.");
            platform_stop(server->process);
            forget_program(server);
            return false;
        case INBOX_MESSAGE:
            break;
    }

    if (size > READ_AT_ONCE) {
        server->reading = allocate(sizeof *server->reading);
        *server->reading = (ReadingJob){server, inbox_take(&server->inbox), body, size, NULL};
        platform_background(read_message, message_read, server->reading);
        return false;
    }

    *message = yyjson_read(body, size, 0);

    return true;
}

static void read_messages(Server *server, yyjson_doc *message) {
    server->receiving = true;

    do {
        if (message && !handle(server, message)) {
            yyjson_doc_free(message);
        }
    } while (next_message(server, &message));

    server->receiving = false;

    if (server->closed) {
        free(server);
    }
}

static void message_read(void *context) {
    ReadingJob *job = context;

    if (job->server) {
        job->server->reading = NULL;
        read_messages(job->server, job->message);
    } else {
        yyjson_doc_free(job->message);
    }

    free(job);
}

static void receive(void *context, const char *bytes, size_t length) {
    Server *server = context;
    inbox_add(&server->inbox, bytes, length);
    read_messages(server, NULL);
}
