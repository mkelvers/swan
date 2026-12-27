#include "borrowing.h"

#include "editor/text/allocate.h"
#include "problems.h"
#include "protocol.h"

#include <string.h>

struct Borrowing {
    Server *server; // NULL if nobody waits for it.
    char *path;
    bool objc;
    char *plain; // As in the server.
    FileStamp plain_stamp;
    char *database;
    FileStamp stamp;
    HeaderCommand found;
};

static Borrower *find_borrower(const Server *server, const char *path) {
    for (size_t i = 0; i < server->borrower_count; i++) {
        if (strcmp(server->borrowers[i].path, path) == 0) {
            return &server->borrowers[i];
        }
    }

    return NULL;
}

static bool same_command(const CompileCommand *a, const CompileCommand *b) {
    bool same = a->count == b->count && strcmp(a->folder, b->folder) == 0;

    for (size_t i = 0; same && i < a->count; i++) {
        same = strcmp(a->words[i], b->words[i]) == 0;
    }

    return same;
}

static void look(void *context) {
    Borrowing *borrowing = context;
    borrowing->database = find_database(borrowing->path);

    if (!borrowing->database) {
        return;
    }

    borrowing->stamp = platform_stamp(borrowing->database);

    if (!borrowing->plain || strcmp(borrowing->plain, borrowing->database) != 0 ||
        borrowing->plain_stamp.file != borrowing->stamp.file || borrowing->plain_stamp.size != borrowing->stamp.size ||
        borrowing->plain_stamp.modified != borrowing->stamp.modified) {
        borrowing->found = find_header_command(borrowing->database, borrowing->path, borrowing->objc);
    }
}

static void use(Server *server, Borrowing *borrowing) {
    HeaderCommand *found = &borrowing->found;
    Borrower *borrower = find_borrower(server, borrowing->path);

    if (found->command.count > 0 && !found->mixed && !found->own) {
        free(server->plain);
        server->plain = duplicate(borrowing->database);
        server->plain_stamp = borrowing->stamp;
    }

    // clangd never gives back a command that it was sent, so a header that has one keeps getting the latest.
    if (found->command.count == 0 || (!borrower && (!found->mixed || found->own))) {
        return;
    }

    if (borrower && same_command(&borrower->command, &found->command)) {
        return;
    }

    if (!borrower) {
        server->borrowers = reallocate(server->borrowers, (server->borrower_count + 1) * sizeof *server->borrowers);
        borrower = &server->borrowers[server->borrower_count++];
        *borrower = (Borrower){.path = duplicate(borrowing->path)};
    }

    free_compile_command(&borrower->command);
    borrower->command = found->command;
    found->command = (CompileCommand){0};
    Document *header = find_document(server, borrower->path);

    // clangd may be reading it with the old command. A new version tells its mistakes apart from those.
    if (header) {
        send_about_document(server, header, "textDocument/didClose");
        header->version++;
    }

    send_borrowed(server, borrower->path, &borrower->command);

    if (header) {
        send_opened(server, header);
    }
}

static void done(void *context) {
    Borrowing *borrowing = context;

    if (borrowing->server) {
        borrowing->server->borrowing = NULL;
        use(borrowing->server, borrowing);
    }

    free_compile_command(&borrowing->found.command);
    free(borrowing->database);
    free(borrowing->plain);
    free(borrowing->path);
    free(borrowing);
}

static void stop_waiting(Server *server) {
    if (server->borrowing) {
        server->borrowing->server = NULL;
        server->borrowing = NULL;
    }
}

static bool knows_objc(void) {
    size_t count;
    const Language *all = languages_all(&count);

    for (size_t i = 0; i < count; i++) {
        if (strcmp(all[i].name, "objc") == 0) {
            return true;
        }
    }

    return false;
}

static bool chooses_folder(const Language *language) {
    const char *argument;

    for (int i = 0; (argument = language_server_argument(language, i)); i++) {
        if (strstr(argument, "-compile-commands-dir")) {
            return true;
        }
    }

    return false;
}

void borrow_command(Server *server) {
    stop_waiting(server);
    const Document *header = &server->edited;
    const char *name = header->path ? language_for_clang(header->language) : NULL;
    size_t length = header->path ? strlen(header->path) : 0;

    if (!name || !server->in_project || length < 2 || strcmp(header->path + length - 2, ".h") != 0 || !knows_objc() ||
        chooses_folder(server->language)) {
        return;
    }

    Borrowing *borrowing = allocate(sizeof *borrowing);
    *borrowing = (Borrowing){.server = server, .path = duplicate(header->path), .objc = strcmp(name, "c") != 0};

    if (server->plain && !find_borrower(server, header->path)) {
        borrowing->plain = duplicate(server->plain);
        borrowing->plain_stamp = server->plain_stamp;
    }

    server->borrowing = borrowing;
    platform_background(look, done, borrowing);
}

void forget_borrowed(Server *server) {
    stop_waiting(server);

    for (size_t i = 0; i < server->borrower_count; i++) {
        free(server->borrowers[i].path);
        free_compile_command(&server->borrowers[i].command);
    }

    free(server->borrowers);
    free(server->plain);
    server->borrowers = NULL;
    server->borrower_count = 0;
    server->plain = NULL;
}
