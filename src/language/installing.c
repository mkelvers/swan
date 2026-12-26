#include "installing.h"

#include "documents/opening.h"
#include "editor/text/allocate.h"
#include "server/download.h"
#include "sides.h"

#include <string.h>

// The names of the servers that are being downloaded.
static struct {
    const char **names;
    size_t count;
} installing;

static size_t place_of(const char *name) {
    size_t place = 0;

    while (place < installing.count && strcmp(installing.names[place], name) != 0) {
        place++;
    }

    return place;
}

static bool is_missing(const Language *language) {
    if (!language_server(language, 0)) {
        return false;
    }

    char *program = server_program(language);
    free(program);

    return !program;
}

static void start_server(const char *name) {
    const Language *language = app.left.path ? language_for(app.left.path) : NULL;
    ServerSource source;

    if (language && language_server_source(language, &source) && strcmp(source.name, name) == 0) {
        server_close(app.server);
        app.server = NULL;
        show_language();
        platform_redraw();
    }
}

static void downloaded(const ServerSource *source, const char *error) {
    installing.names[place_of(source->name)] = installing.names[installing.count - 1];
    installing.count--;

    if (error) {
        fprintf(stderr, "swan: %s: Couldn't install it. %s\n", source->name, error);
    } else {
        start_server(source->name);
    }
}

static void install(const ServerSource *source) {
    // Several languages can have the same server, and the command can be used again before it is there.
    if (place_of(source->name) < installing.count) {
        return;
    }

    installing.names = reallocate(installing.names, (installing.count + 1) * sizeof *installing.names);
    installing.names[installing.count++] = source->name;
    download_server(source, downloaded);
}

void install_servers(void) {
    size_t count;
    const Language *languages = languages_all(&count);

    for (size_t i = 0; i < count; i++) {
        ServerSource source;

        if (!is_missing(&languages[i])) {
            continue;
        }

        if (language_server_source(&languages[i], &source)) {
            install(&source);
        } else {
            language_report(&languages[i], "Its server is missing, and languages.toml has no complete download.");
        }
    }
}

void stop_installing(void) {
    free(installing.names);
    installing.names = NULL;
    installing.count = 0;
}
