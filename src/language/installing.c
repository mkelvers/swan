#include "installing.h"

#include "documents/opening.h"
#include "editor/text/allocate.h"
#include "server/download.h"
#include "sides.h"

#include <string.h>

typedef struct {
    const char *name;
    bool asked;
    bool downloading;
} Known;

static struct {
    Known *known;
    size_t count;
    bool waiting;
    // What the action says at the end. NULL unless it was used.
    char *report;
} installing;

static Known *known_server(const char *name) {
    for (size_t i = 0; i < installing.count; i++) {
        if (strcmp(installing.known[i].name, name) == 0) {
            return &installing.known[i];
        }
    }

    installing.known = reallocate(installing.known, (installing.count + 1) * sizeof *installing.known);
    installing.known[installing.count] = (Known){.name = name};

    return &installing.known[installing.count++];
}

static bool is_downloading(void) {
    for (size_t i = 0; i < installing.count; i++) {
        if (installing.known[i].downloading) {
            return true;
        }
    }

    return false;
}

static bool is_missing(const Language *language) {
    ServerCommand command;
    bool found = server_command(language, &command);
    free_command(&command);

    return !found && language_server(language, 0);
}

static void add_to_report(const char *name, const char *version, const char *result) {
    size_t length = strlen(installing.report);
    size_t size = length + strlen(name) + strlen(version) + strlen(result) + sizeof "\n : ";
    installing.report = reallocate(installing.report, size);
    snprintf(installing.report + length, size - length, "%s%s%s%s: %s", length > 0 ? "\n" : "", name,
             *version ? " " : "", version, result);
}

static void show_report(void) {
    char *report = installing.report;
    installing.report = NULL;
    tell("Language servers", *report ? report : "Every server that your languages use is installed.");
    free(report);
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
    known_server(source->name)->downloading = false;

    if (!error) {
        start_server(source->name);
    }

    if (installing.report) {
        add_to_report(source->name, source->version, error ? error : "Installed.");

        if (!is_downloading()) {
            show_report();
        }
    } else if (error) {
        char title[ERROR_LIMIT];
        snprintf(title, sizeof title, "Couldn’t install “%.150s”", source->name);
        tell(title, error);
    }
}

static void download(const ServerSource *source) {
    Known *known = known_server(source->name);

    if (!known->downloading) {
        known->asked = true;
        known->downloading = true;
        download_server(source, downloaded);
    }
}

static bool should_ask(ServerSource *source) {
    const Language *language = app.left.path ? language_for(app.left.path) : NULL;

    return language && language_server_source(language, source) && !known_server(source->name)->asked &&
           is_missing(language) && !server_declined(source);
}

static void describe_origin(const ServerSource *source, char *text, size_t size) {
    if (source->package) {
        snprintf(text, size, "It is “%.200s” from npm, which also chooses the other packages that it needs.%s",
                 source->package,
                 server_needs_node(source) ? " Swan needs Node to run it, and downloads that from nodejs.org." : "");
        return;
    }

    const char *after = strstr(source->url, "://");
    const char *site = after ? after + 3 : source->url;
    size_t length = strcspn(site, "/");
    snprintf(text, size, "It comes from %.*s.", (int)(length < 200 ? length : 200), site);
}

static void ask(void *context) {
    (void)context;
    ServerSource source;
    installing.waiting = false;

    if (!should_ask(&source)) {
        return;
    }

    static const char *const buttons[] = {"Download", "Not Now"};
    char origin[2 * ERROR_LIMIT];
    char title[ERROR_LIMIT];
    char detail[4 * ERROR_LIMIT];
    describe_origin(&source, origin, sizeof origin);
    snprintf(title, sizeof title, "Download %.100s %.50s?", source.name, source.version);
    snprintf(detail, sizeof detail,
             "It finds mistakes and suggests what to type. %s\n\nAfter Not Now, Swan won’t ask again. "
             "You can still get it with “language: install servers” in the command panel.",
             origin);
    known_server(source.name)->asked = true;

    if (platform_ask(title, detail, buttons, 2) == 0) {
        download(&source);
    } else {
        decline_server(&source);
    }
}

void offer_server(void) {
    ServerSource source;

    // The file is still being opened, and a question would show it half done.
    if (!installing.waiting && should_ask(&source)) {
        installing.waiting = true;
        platform_after(0, ask, NULL);
    }
}

void install_servers(void) {
    size_t count;
    const Language *languages = languages_all(&count);
    installing.report = installing.report ? installing.report : duplicate("");

    for (size_t i = 0; i < count; i++) {
        ServerSource source;

        if (!is_missing(&languages[i])) {
            continue;
        }

        if (language_server_source(&languages[i], &source)) {
            download(&source);
        } else {
            add_to_report(languages[i].name, "", "Its server is missing, and languages.toml has no complete download.");
        }
    }

    if (!is_downloading()) {
        show_report();
    }
}

void stop_installing(void) {
    free(installing.known);
    free(installing.report);
    installing.known = NULL;
    installing.count = 0;
    installing.waiting = false;
    installing.report = NULL;
}
