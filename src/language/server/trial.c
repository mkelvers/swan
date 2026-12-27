#include "trial.h"

#include "connection.h"

#include <stdlib.h>

enum { TRIAL_SECONDS = 60 };

static struct {
    Server server;
    void (*done)(bool works); // NULL if none is running.
    size_t number;
} trial;

void stop_trial(void) {
    if (trial.server.process) {
        platform_stop(trial.server.process);
    }

    inbox_clear(&trial.server.inbox);
    free(trial.server.root);
    trial.server = (Server){0};
    trial.done = NULL;
    trial.number++;
}

static void finish(bool works) {
    void (*done)(bool works) = trial.done;
    stop_trial();
    done(works);
}

static void receive(void *context, const char *bytes, size_t length) {
    (void)context;
    const char *body;
    size_t size;
    InboxState state;
    inbox_add(&trial.server.inbox, bytes, length);

    while ((state = inbox_next(&trial.server.inbox, &body, &size)) == INBOX_MESSAGE) {
        yyjson_doc *message = yyjson_read(body, size, 0);
        yyjson_val *root = yyjson_doc_get_root(message);
        bool answer = !yyjson_obj_get(root, "method") && yyjson_obj_get(root, "id");
        bool works = yyjson_is_obj(yyjson_obj_get(yyjson_obj_get(root, "result"), "capabilities"));
        yyjson_doc_free(message);

        if (answer) {
            finish(works);
            return;
        }
    }

    if (state == INBOX_BROKEN) {
        finish(false);
    }
}

static void ended(void *context) {
    (void)context;
    // It is gone already, so nothing is left to stop.
    trial.server.process = NULL;
    finish(false);
}

static void out_of_time(void *number) {
    if (trial.done && (size_t)number == trial.number) {
        finish(false);
    }
}

void try_server(const Language *language, const char *version, void (*done)(bool works)) {
    ServerCommand command;
    char *folder = platform_data_folder();
    bool found = server_command_of(language, version, &command);
    trial.done = done;
    trial.server = (Server){.language = language, .root = folder};
    trial.server.process =
        found && folder ? start_command(language, &command, folder, receive, ended, NULL) : NULL;

    if (!trial.server.process) {
        free_command(&command);
        finish(false);
        return;
    }

    send_initialize(&trial.server, &command);
    free_command(&command);
    platform_after(TRIAL_SECONDS, out_of_time, (void *)trial.number);
}
