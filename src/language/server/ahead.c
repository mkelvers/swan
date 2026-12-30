#include "ahead.h"

#include "editor/text/allocate.h"
#include "protocol.h"
#include "reading.h"

#include <string.h>

void send_ahead(Server *server) {
    if (server->ahead_count == 0) {
        return;
    }

    send_commands(server, server->ahead, server->ahead_count);
    yyjson_mut_val *parameters;
    yyjson_mut_doc *message = new_call("workspace/symbol", &parameters);
    yyjson_mut_obj_add_str(message, parameters, "query", "");
    // The server can still tell about earlier work. What it tells after this answer is about these files.
    server->ahead_request = send_request(server, message);
}

void read_progress(Server *server, yyjson_val *parameters) {
    yyjson_val *kind = yyjson_obj_get(yyjson_obj_get(parameters, "value"), "kind");

    if (!server->ahead_begun || !yyjson_equals_str(kind, "end") ||
        !yyjson_equals_str(yyjson_obj_get(parameters, "token"), "backgroundIndexProgress")) {
        return;
    }

    server->ahead_begun = false;

    ReadFile *files = server->ahead;
    size_t count = server->ahead_count;
    server->ahead = NULL;
    server->ahead_count = 0;

    for (size_t i = 0; i < count; i++) {
        add_read(server, files[i]);
    }

    free(files);
}

void server_read_ahead(Server *server, const ServerFile *files, size_t count) {
    if (!server || server->reads_ahead || count == 0) {
        return;
    }

    server->reads_ahead = true;
    server->ahead = allocate(count * sizeof *server->ahead);

    for (size_t i = 0; i < count; i++) {
        bool open = server->edited.path && strcmp(server->edited.path, files[i].path) == 0;

        if (!open && !find_read(server, files[i].path)) {
            server->ahead[server->ahead_count++] = (ReadFile){duplicate(files[i].path), files[i].stamp, false};
        }
    }

    if (server->ready) {
        send_ahead(server);
    }
}
