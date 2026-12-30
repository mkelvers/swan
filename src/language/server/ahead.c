#include "ahead.h"

#include "editor/text/allocate.h"
#include "protocol.h"
#include "reading.h"
#include "search.h"

#include <string.h>

struct CheckJob {
    Server *server; // NULL once it doesn't wait for the job any more.
    ReadFile *files;
    size_t count;
};

void forget_ahead(Server *server) {
    server->ahead_request = 0;
    server->ahead_begun = false;

    if (server->checking) {
        server->checking->server = NULL;
        server->checking = NULL;
    }
}

void send_ahead(Server *server) {
    if (server->ahead_count == 0) {
        return;
    }

    forget_ahead(server);

    send_commands(server, server->ahead, server->ahead_count);
    yyjson_mut_val *parameters;
    yyjson_mut_doc *message = new_call("workspace/symbol", &parameters);
    yyjson_mut_obj_add_str(message, parameters, "query", "");
    // The server can still tell about earlier work. What it told last before this answer is about these files too.
    server->ahead_request = send_request(server, message);
}

void add_ahead(Server *server, ReadFile file) {
    forget_read(server, file.path);
    server->ahead = reallocate(server->ahead, (server->ahead_count + 1) * sizeof *server->ahead);
    server->ahead[server->ahead_count++] = file;
}

bool reads_ahead(const Server *server) {
    return server->ahead_request || server->ahead_begun || server->checking;
}

static void finish(Server *server, bool read) {
    ReadFile *files = server->ahead;
    size_t count = server->ahead_count;
    server->ahead = NULL;
    server->ahead_count = 0;
    forget_ahead(server);

    for (size_t i = 0; i < count; i++) {
        if (read) {
            add_read(server, files[i]);
        } else {
            doubt_read(server, files[i].path);
            free(files[i].path);
        }
    }

    free(files);
}

void stop_ahead(Server *server) {
    finish(server, false);
}

// Keeps only those that are there and can't be read.
static void check_files(void *context) {
    CheckJob *job = context;
    size_t kept = 0;

    for (size_t i = 0; i < job->count; i++) {
        ReadFile file = job->files[i];
        char error[ERROR_LIMIT];
        char *bytes;
        size_t length;
        bool read = platform_read(file.path, &bytes, &length, &file.stamp, error);

        if (read) {
            free(bytes);
        } else {
            file.stamp = platform_stamp(file.path);
        }

        if (read || !has_stamp(file.stamp)) {
            free(file.path);
        } else {
            job->files[kept++] = file;
        }
    }

    job->count = kept;
}

static void files_checked(void *context) {
    CheckJob *job = context;
    Server *server = job->server;

    if (server) {
        finish(server, true);
    }

    for (size_t i = 0; i < job->count; i++) {
        // It can have been opened since.
        if (server && find_read(server, job->files[i].path)) {
            read_changed(server, job->files[i].path, job->files[i].stamp);
            doubt_read(server, job->files[i].path);
        }

        free(job->files[i].path);
    }

    free(job->files);
    free(job);

    if (server) {
        index_moved(server, true);
    }
}

// clangd doesn't tell about files that it couldn't read.
static void check_ahead(Server *server) {
    CheckJob *job = allocate(sizeof *job);
    *job = (CheckJob){server, allocate(server->ahead_count * sizeof *job->files), server->ahead_count};

    for (size_t i = 0; i < job->count; i++) {
        job->files[i] = server->ahead[i];
        job->files[i].path = duplicate(server->ahead[i].path);
    }

    forget_ahead(server);
    server->checking = job;
    platform_background(check_files, files_checked, job);
}

void begin_ahead(Server *server) {
    server->ahead_request = 0;

    if (server->index == INDEX_IDLE) {
        check_ahead(server);
    } else {
        server->ahead_begun = true;
    }
}

void read_progress(Server *server, yyjson_val *parameters) {
    yyjson_val *kind = yyjson_obj_get(yyjson_obj_get(parameters, "value"), "kind");

    if (!yyjson_equals_str(yyjson_obj_get(parameters, "token"), "backgroundIndexProgress")) {
        return;
    }

    server->index = yyjson_equals_str(kind, "end") ? INDEX_IDLE : INDEX_BUSY;

    if (server->ahead_begun && server->index == INDEX_IDLE) {
        check_ahead(server);
    }

    index_moved(server, false);
}

void server_read_ahead(Server *server, const ServerFile *files, size_t count) {
    if (!server || server->reads_ahead || count == 0) {
        return;
    }

    server->reads_ahead = true;
    // A search can have left some that are still being read.
    server->ahead = reallocate(server->ahead, (server->ahead_count + count) * sizeof *server->ahead);

    for (size_t i = 0; i < count; i++) {
        bool open = server->edited.path && strcmp(server->edited.path, files[i].path) == 0;

        if (!open && !find_read(server, files[i].path)) {
            server->ahead[server->ahead_count++] = (ReadFile){.path = duplicate(files[i].path), .stamp = files[i].stamp};
        }
    }

    if (server->ready) {
        send_ahead(server);
    }
}
