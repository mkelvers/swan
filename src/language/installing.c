#include "installing.h"

#include "documents/opening.h"
#include "editor/text/allocate.h"
#include "notice.h"
#include "server/download.h"
#include "server/trial.h"
#include "sides.h"
#include "syntax/install.h"

#include <string.h>

typedef struct {
    ServerSource source;
    const Language *language; // The first one that needs it.
    bool missing;
    bool server; // And not only something that one needs.
} Step;

static struct {
    Step *steps;
    size_t count;
    size_t current;
    char *version; // The one that is being tried.
    bool asked;
    bool failed;
    float before; // The part of the progress that the grammars had.
} installing;

static bool is_node(const Step *step) {
    return step->source.kind == DOWNLOAD_NODE;
}

static void add_step(ServerSource source, const Language *language, bool check, bool server) {
    bool missing = !is_downloaded(&source);

    for (size_t i = 0; i < installing.count; i++) {
        if (strcmp(installing.steps[i].source.name, source.name) == 0) {
            return;
        }
    }

    if (missing || check) {
        installing.steps = reallocate(installing.steps, (installing.count + 1) * sizeof *installing.steps);
        installing.steps[installing.count++] = (Step){source, language, missing, server};
    }
}

static void add_steps(bool check) {
    size_t count;
    const Language *languages = languages_all(&count);

    for (size_t i = 0; i < count; i++) {
        const Language *language = &languages[i];
        ServerSource source;

        if (!language_server(language) || server_is_own(language)) {
            continue;
        }

        if (!language_server_source(language, &source)) {
            if (installing.asked) {
                language_report(language, "Its server is missing, and languages.toml has no complete download.");
            }

            continue;
        }

        // Its servers can only be tried once it is there.
        if (source.needs_node) {
            add_step(node_source(), language, check, false);
        }

        ServerSource need;

        for (int j = 0; language_server_need(language, j, &need); j++) {
            add_step(need, language, check, false);
        }

        add_step(source, language, check, true);
    }
}

static void start_server(const char *name) {
    const Language *language = app.left.path ? language_for(app.left.path) : NULL;
    const char *server = language ? language_server(language) : NULL;

    if (server && strcmp(server, name) == 0) {
        server_close(app.server);
        app.server = NULL;
        show_language();
        platform_redraw();
    }
}

static void fail(const Step *step, const char *error) {
    const char *what = is_node(step) ? "Node" : step->server ? "its language server" : step->source.name;
    size_t size = strlen(what) + strlen(error) + sizeof "Couldn’t install . ";
    char *problem = allocate(size);
    snprintf(problem, size, "Couldn’t %s %s. %s", step->missing ? "install" : "update", what, error);
    installing.failed = true;

    // With an older version there is nothing that anybody has to know.
    if (step->missing || installing.asked) {
        language_report(step->language, problem);
    } else {
        fprintf(stderr, "swan: %s: %s\n", step->language->name, problem);
    }

    free(problem);
}

static void show_step(const Step *step) {
    if (step->missing || installing.asked) {
        float part = (float)(installing.current + 1) / (float)(installing.count + 1);
        show_progress(installing.before + (1 - installing.before) * part);
    }
}

static void end_steps(void) {
    if (!installing.failed) {
        servers_checked();
    }

    show_progress(0);
    stop_installing();
}

static void downloaded(const ServerSource *source, const char *version, const char *error);

static void next_step(void) {
    ServerSource node = node_source();

    // Without Node, which has failed already, none of them can work.
    while (installing.current < installing.count && installing.steps[installing.current].source.needs_node &&
           !is_downloaded(&node)) {
        installing.current++;
    }

    if (installing.current == installing.count) {
        end_steps();
        return;
    }

    const Step *step = &installing.steps[installing.current];
    show_step(step);
    download_server(&step->source, downloaded);
}

static void use_version(void) {
    const Step *step = &installing.steps[installing.current];
    accept_version(&step->source, installing.version);

    if (step->missing) {
        start_server(language_server(step->language));
    }
}

static void tried(bool works) {
    const Step *step = &installing.steps[installing.current];

    if (works) {
        use_version();
    } else {
        reject_version(&step->source, installing.version);
        fail(step, "The newest version doesn’t start.");
    }

    free(installing.version);
    installing.version = NULL;
    installing.current++;
    next_step();
}

static void downloaded(const ServerSource *source, const char *version, const char *error) {
    (void)source;

    // Swan may be quitting.
    if (installing.current >= installing.count) {
        return;
    }

    const Step *step = &installing.steps[installing.current];

    if (version) {
        installing.version = duplicate(version);

        if (step->server) {
            try_server(step->language, version, tried);
        } else {
            tried(true);
        }

        return;
    }

    if (error) {
        fail(step, error);
    }

    installing.current++;
    next_step();
}

static void begin(bool asked) {
    // Using the command again meanwhile changes nothing.
    if (installing.count > 0) {
        installing.asked |= asked;
        return;
    }

    installing.asked = asked;
    add_steps(asked || servers_need_check());

    if (installing.count > 0) {
        next_step();
    } else {
        show_progress(0);
        stop_installing();
    }
}

static void language_progress(size_t current, size_t count) {
    const float share = 0.5f;

    if (current < count) {
        installing.before = share;
        show_progress(share * (float)(current + 1) / (float)(count + 1));
    } else {
        begin(false);
    }
}

void install_servers(void) {
    begin(true);
}

static void delete_leftovers(void *context) {
    platform_delete_leftovers(NULL);
    char *data = platform_data_folder();
    static const char *const places[] = {"Servers", "Languages"};

    for (size_t i = 0; data && i < sizeof places / sizeof *places; i++) {
        char *place = path_join(data, places[i]);
        platform_delete_leftovers(place);
        free(place);
    }

    free(data);
}

static void leftovers_deleted(void *context) {
}

void start_installing(void) {
    platform_background(delete_leftovers, leftovers_deleted, NULL);
    install_languages(language_installed, language_progress);
}

void stop_installing(void) {
    stop_trial();
    free(installing.steps);
    free(installing.version);
    memset(&installing, 0, sizeof installing);
}
