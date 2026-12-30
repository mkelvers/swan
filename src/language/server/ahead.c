#include "ahead.h"

#include "editor/text/allocate.h"
#include "protocol.h"
#include "reading.h"
#include "search.h"

#include <string.h>

void send_ahead(Server *server) {
    if (server->ahead_count == 0) {
        return;
    }

    send_commands(server, server->ahead, server->ahead_count);
    yyjson_mut_val *parameters;
    yyjson_mut_doc *message = new_call("workspace/symbol", &parameters);
    yyjson_mut_obj_add_str(message, parameters, "query", "");
    // The server can still tell about earlier work. What it told last before this answer is about these files too.
    server->ahead_request = send_request(server, message);
    server->ahead_begun = false;
}

void add_ahead(Server *server, ReadFile file) {
    forget_read(server, file.path);
    server->ahead = reallocate(server->ahead, (server->ahead_count + 1) * sizeof *server->ahead);
    server->ahead[server->ahead_count++] = file;
}

bool reads_ahead(const Server *server) {
    return server->ahead_request || server->ahead_begun;
}

static void finish(Server *server, bool read) {
    ReadFile *files = server->ahead;
    size_t count = server->ahead_count;
    server->ahead = NULL;
    server->ahead_count = 0;
    server->ahead_request = 0;
    server->ahead_begun = false;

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

void begin_ahead(Server *server) {
    server->ahead_request = 0;

    if (server->index == INDEX_IDLE) {
        finish(server, true);
        index_moved(server, true);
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
    bool finished = server->ahead_begun && server->index == INDEX_IDLE;

    if (finished) {
        finish(server, true);
    }

    index_moved(server, finished);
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
