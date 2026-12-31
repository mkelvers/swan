#include "server.h"

#include "ahead.h"
#include "completion.h"
#include "editor/text/allocate.h"
#include "options.h"
#include "paths.h"
#include "problems.h"
#include "protocol.h"
#include "questions.h"
#include "reading.h"
#include "references.h"
#include "search.h"

#include <string.h>

enum { TEXT_LIMIT = 16 * 1024 * 1024 };

static void clear_document(Document *document) {
    clear_problems(document);
    free(document->path);
    free(document->uri);
    buffer_free(document->text);
    document->path = NULL;
    document->uri = NULL;
    document->text = NULL;
}

static void remember_link(Server *server, const char *path) {
    char *real = language_for_clang(server->language) ? without_folder_links(path) : NULL;
    size_t i = 0;

    if (!real || strcmp(real, path) == 0) {
        free(real);
        return;
    }

    while (i < server->linked_count && strcmp(server->linked[i].path, path) != 0) {
        i++;
    }

    if (i == server->linked_count) {
        server->linked = reallocate(server->linked, ++server->linked_count * sizeof *server->linked);
        server->linked[i] = (LinkedFile){.path = duplicate(path)};
    }

    free(server->linked[i].real);
    server->linked[i].real = real;
    server->linked[i].stamp = (FileStamp){0};
}

static void open_document(Server *server, const Language *language, const char *path, const Buffer *text) {
    Document *document = &server->edited;
    forget_references(server);
    // It may be left with changes that are never saved.
    doubt_read(server, path);
    remember_link(server, path);
    document->language = language;
    document->path = duplicate(path);
    document->uri = uri_for(path);
    document->text = buffer_copy(text);
    document->version++;

    if (server->ready) {
        send_opened(server, document);
        ask_problems(server);
    }
}

static void close_document(Server *server) {
    forget_answers(server);
    forget_pull(server);

    if (rest_search(server)) {
        return;
    }

    forget_references(server);

    if (server->edited.path && server->ready) {
        send_about_document(server, &server->edited, "textDocument/didClose");
    }

    clear_document(&server->edited);
}

void server_rest(Server *server) {
    if (server) {
        server_forget_suggestions(server);
        close_document(server);
    }
}

static const Language *served_language(const char *path, const Buffer *text) {
    const Language *language = path && *path == '/' ? language_for(path) : NULL;

    return language && language_server(language) && buffer_length(text) <= TEXT_LIMIT ? language : NULL;
}

bool server_has_project(const Server *server) {
    return server && server->in_project;
}

bool server_wants_headers(const Server *server) {
    return server && !server->in_project && server->edited.path && language_for_clang(server->language);
}

static void free_headers(Server *server) {
    for (size_t i = 0; i < server->header_count; i++) {
        free(server->headers[i]);
    }

    free(server->headers);
    server->headers = NULL;
    server->header_count = 0;
}

void server_use_headers(Server *server, const char *const *options, size_t count) {
    bool same = server->knows_headers && count == server->header_count;

    for (size_t i = 0; i < count && same; i++) {
        same = strcmp(server->headers[i], options[i]) == 0;
    }

    if (same) {
        return;
    }

    free_headers(server);
    server->headers = allocate(count * sizeof *server->headers);
    server->header_count = count;
    server->knows_headers = true;
    read_again(server);

    for (size_t i = 0; i < count; i++) {
        server->headers[i] = duplicate(options[i]);
    }

    if (server->ready && server->edited.path) {
        send_command(server, server->edited.path);
    }
}

bool server_exists(const char *path, const Buffer *text) {
    return served_language(path, text);
}

static bool fits(const Server *server, const Language *language, const char *path, const char *root,
                 bool in_project) {
    if (strcmp(language_server(server->language), language_server(language)) != 0) {
        return false;
    }

    // Only this project says how it uses the file, such as with which versions and settings.
    if (led_to(server, path)) {
        return true;
    }

    if (in_project) {
        return strcmp(server->root, root) == 0 && (server->in_project || !options_name_lone_file(language));
    }

    return !options_name_lone_file(language) || (server->lone_file && strcmp(server->lone_file, path) == 0);
}

bool server_fits(const Server *server, const char *path, const Buffer *text) {
    const Language *language = served_language(path, text);

    if (!server || !language) {
        return false;
    }

    bool in_project;
    char *root = find_root(language, path, &in_project);
    bool same = fits(server, language, path, root, in_project);
    free(root);

    return same;
}

Server *server_open(Server *previous, const char *path, const Buffer *text) {
    const Language *language = served_language(path, text);

    if (!language) {
        server_close(previous);
        return NULL;
    }

    if (find_document(previous, path)) {
        server_update(previous, text);
        return previous;
    }

    bool in_project;
    char *root = find_root(language, path, &in_project);

    if (previous && previous->process && fits(previous, language, path, root, in_project)) {
        free(root);
        server_rest(previous);
        previous->language = language;
        open_document(previous, language, path, text);

        return previous;
    }

    server_close(previous);
    Server *server = allocate(sizeof *server);
    *server = (Server){.language = language, .root = root, .in_project = in_project};
    server->lone_file = in_project ? NULL : duplicate(path);
    open_document(server, language, path, text);
    start_program(server);

    return server;
}

static bool splits_newline(const Buffer *text, size_t offset) {
    char around[2];

    return offset > 0 && buffer_read(text, offset - 1, 2, around) == 2 && memcmp(around, "\r\n", 2) == 0;
}

// Some servers move a position between \r and \n, so a change never starts or ends there.
static Change around_newlines(const Buffer *before, const Buffer *after, Change change) {
    if (splits_newline(before, change.start) || splits_newline(after, change.start)) {
        change.start--;
    }

    if (splits_newline(before, change.old_end)) {
        change.old_end++;
        change.new_end++;
    }

    return change;
}

void server_update(Server *server, const Buffer *text) {
    Change change;

    if (!server || !server->edited.path || !buffer_difference(server->edited.text, text, &change)) {
        return;
    }

    server->edited.version++;
    forget_answers(server);
    forget_references(server);

    if (server->ready && server->sync != SYNC_NONE) {
        send_changed(server, text, around_newlines(server->edited.text, text, change));
    }

    move_problems(&server->edited, change);
    buffer_restore(server->edited.text, text);

    if (server->sync != SYNC_NONE) {
        ask_problems(server);
    }
}

void server_saved(Server *server) {
    if (!server || !server->edited.path || !server->ready) {
        return;
    }

    if (server->wants_saves) {
        send_about_document(server, &server->edited, "textDocument/didSave");
    }

    ask_problems(server);
}

void server_close(Server *server) {
    if (!server) {
        return;
    }

    if (server->process) {
        forget_question(server);
        yyjson_mut_doc *shutdown = new_message();
        yyjson_mut_obj_add_str(shutdown, yyjson_mut_doc_get_root(shutdown), "method", "shutdown");
        send_request(server, shutdown);
        yyjson_mut_doc *leave = new_message();
        yyjson_mut_obj_add_str(leave, yyjson_mut_doc_get_root(leave), "method", "exit");
        send_message(server, leave);
        platform_stop(server->process);
        server->process = NULL;
    }

    forget_answers(server);
    forget_references(server);
    clear_document(&server->edited);
    clear_suggestions(server);
    forget_inbox(server);
    free(server->root);
    free(server->lone_file);
    free_headers(server);

    for (size_t i = 0; i < server->led_count; i++) {
        free(server->led[i]);
    }

    free(server->led);

    for (size_t i = 0; i < server->linked_count; i++) {
        free(server->linked[i].path);
        free(server->linked[i].real);
    }

    free(server->linked);
    forget_ahead(server);
    forget_all_read(server);

    if (server->receiving) {
        server->closed = true;
    } else {
        free(server);
    }
}
