#include "server.h"

#include "completion.h"
#include "editor/text/allocate.h"
#include "paths.h"
#include "problems.h"
#include "protocol.h"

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

static void open_document(Server *server, Document *document, const Language *language, const char *path,
                          const Buffer *text) {
    document->language = language;
    document->path = duplicate(path);
    document->uri = uri_for(path);
    document->text = buffer_copy(text);
    document->version++;

    if (server->ready) {
        send_opened(server, document);
    }
}

static void close_document(Server *server, Document *document) {
    server->describe_request = 0;
    server->define_request = 0;

    if (document->path && server->ready) {
        send_about_document(server, document, "textDocument/didClose");
    }

    clear_document(document);
}

void server_rest(Server *server) {
    if (server) {
        server_forget_suggestions(server);
        close_document(server, &server->shown);
        close_document(server, &server->edited);
    }
}

// Returns NULL if the file gets no server.
static const Language *served_language(const char *path, const Buffer *text) {
    const Language *language = path && *path == '/' ? language_for(path) : NULL;

    return language && language_server(language, 0) && buffer_length(text) <= TEXT_LIMIT ? language : NULL;
}

bool server_exists(const char *path, const Buffer *text) {
    return served_language(path, text);
}

// Languages with the same server share its settings, and so the text itself.
static bool fits(const Server *server, const Language *language, const char *root, bool in_project) {
    return language_server(server->language, 0) == language_server(language, 0) &&
           (!in_project || strcmp(server->root, root) == 0);
}

bool server_fits(const Server *server, const char *path, const Buffer *text) {
    const Language *language = served_language(path, text);

    if (!server || !language) {
        return false;
    }

    bool in_project;
    char *root = find_root(language, path, &in_project);
    bool same = fits(server, language, root, in_project);
    free(root);

    return same;
}

static bool is_edited(const Server *server, const char *path) {
    return server->edited.path && strcmp(server->edited.path, path) == 0;
}

Server *server_open(Server *previous, const char *path, const Buffer *text) {
    const Language *language = served_language(path, text);

    if (!language) {
        server_close(previous);
        return NULL;
    }

    if (previous && is_edited(previous, path)) {
        server_update(previous, text);
        return previous;
    }

    bool in_project;
    char *root = find_root(language, path, &in_project);

    if (previous && previous->process && fits(previous, language, root, in_project)) {
        free(root);
        server_rest(previous);
        previous->language = language;
        open_document(previous, &previous->edited, language, path, text);

        return previous;
    }

    server_close(previous);
    Server *server = allocate(sizeof *server);
    *server = (Server){.language = language, .root = root};
    open_document(server, &server->edited, language, path, text);
    start_program(server);

    return server;
}

void server_show(Server *server, const char *path, const Buffer *text) {
    if (!server) {
        return;
    }

    close_document(server, &server->shown);
    const Language *language = path ? language_for(path) : NULL;
    bool same = language && language_server(language, 0) == language_server(server->language, 0);

    if (same && !is_edited(server, path) && buffer_length(text) <= TEXT_LIMIT) {
        open_document(server, &server->shown, language, path, text);
    }
}

bool server_shows(const Server *server) {
    return server && server->shown.path;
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
    server->describe_request = 0;
    server->define_request = 0;

    if (server->ready && server->sync != SYNC_NONE) {
        send_changed(server, text, around_newlines(server->edited.text, text, change));
    }

    move_problems(&server->edited, change);
    buffer_free(server->edited.text);
    server->edited.text = buffer_copy(text);
}

void server_saved(Server *server) {
    if (server && server->edited.path && server->ready && server->wants_saves) {
        send_about_document(server, &server->edited, "textDocument/didSave");
    }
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
    }

    clear_document(&server->edited);
    clear_document(&server->shown);
    clear_suggestions(server);
    inbox_clear(&server->inbox);
    free(server->root);
    free(server);
}
