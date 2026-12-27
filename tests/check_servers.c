#include "examples.h"

#include "language/server/download.h"
#include "language/server/server.h"
#include "language/server/trial.h"

#include <CoreFoundation/CoreFoundation.h>

void platform_redraw(void) {
}

// The tests have limits of their own.
void platform_after(double seconds, void (*callback)(void *), void *context) {
}

char *platform_resource(const char *name) {
    char path[64];
    snprintf(path, sizeof path, "build/%s", name);

    return strdup(path);
}

void platform_background(void (*work)(void *), void (*done)(void *), void *context) {
    work(context);
    done(context);
}

static char version[128];
static bool failed;

static void downloaded(const ServerSource *source, const char *new_version, const char *error) {
    snprintf(version, sizeof version, "%s", new_version ? new_version : "");
    failed = error;

    if (error) {
        fprintf(stderr, "%s: %s\n", source->name, error);
    }
}

static bool answered;
static bool worked;

static void tried(bool works) {
    answered = true;
    worked = works;
}

static bool was_tried(void) {
    return answered;
}

static Server *server;
static char path[PATH_MAX];

static bool has_problem(void) {
    size_t count;
    server_problems(server, path, &count);

    return count > 0;
}

static bool wait_for(bool (*condition)(void), double seconds) {
    for (double end = platform_time() + seconds; !condition() && platform_time() < end;) {
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, true);
    }

    return condition();
}

static bool get(const ServerSource *source, const Language *language) {
    download_server(source, downloaded);

    if (failed || !*version) {
        return !failed;
    }

    if (language) {
        answered = false;
        try_server(language, version, tried);

        if (!wait_for(was_tried, 70) || !worked) {
            return false;
        }
    }

    accept_version(source, version);

    return is_downloaded(source);
}

static char *description;
static bool described;

static void describe(const char *text, bool markdown) {
    (void)markdown;
    free(description);
    description = text ? strdup(text) : NULL;
    described = true;
}

static bool was_described(void) {
    return described;
}

static void suggested(void) {
    answered = true;
}

// The server finds it by the line at the top of the settings.
static void copy_schema(void) {
    size_t length;
    char *text = read_file("src/settings.schema.json", &length);
    char place[PATH_MAX];
    snprintf(place, sizeof place, "%s/%s", getenv("HOME"), "settings.schema.json");
    FILE *file = fopen(place, "w");
    CHECK(file && fwrite(text, 1, length, file) == length && fclose(file) == 0);
    free(text);
}

static bool suggests(size_t offset, const char *label, const char *inserted) {
    answered = false;
    CHECK(server_suggest(server, offset, 0, suggested) && wait_for(was_tried, 30));
    size_t count;
    bool incomplete;
    const Suggestion *found = server_suggestions(server, &count, &incomplete);

    for (size_t i = 0; i < count; i++) {
        if (strcmp(found[i].label, label) == 0) {
            return strcmp(found[i].edits[0].text, inserted) == 0;
        }
    }

    return false;
}

static void replace_text(Buffer *text, const char *code) {
    buffer_replace(text, 0, buffer_length(text), code, strlen(code));
    server_update(server, text);
}

#define SCHEMA_LINE "#:schema ./settings.schema.json\n\n"

static bool knows_settings(Buffer *text) {
    size_t start = strlen(SCHEMA_LINE);
    size_t count;
    const Problem *problems = server_problems(server, path, &count);
    bool marks = count == 1 && problems[0].start == start + strlen("theme = ") && strstr(problems[0].message, "light");

    replace_text(text, SCHEMA_LINE "theme = \"dark\"\nfont_size = 13\n");

    for (size_t i = 0; i < 2; i++) {
        described = false;
        size_t offset = start + (i ? strlen("theme = \"dark\"\n") : 0);
        CHECK(server_describe(server, path, offset, describe) && wait_for(was_described, 30));
        marks = marks && description && strstr(description, i ? "size of the text" : "colours");
    }

    replace_text(text, SCHEMA_LINE "f\n");
    bool names = suggests(start + 1, "font_size", "font_size");
    replace_text(text, SCHEMA_LINE "theme = \"\"\n");

    return marks && names && suggests(start + strlen("theme = \""), "\"dark\"", "\"dark\"");
}

static bool check(const char *name, const char *code) {
    snprintf(path, sizeof path, "%s/%s", getenv("HOME"), name);
    FILE *file = fopen(path, "w");
    CHECK(file && fputs(code, file) >= 0 && fclose(file) == 0);
    const Language *language = language_for(path);
    ServerSource source;
    CHECK(language && language_server_source(language, &source));
    bool settings = strcmp(language->name, "toml") == 0;

    if (settings) {
        copy_schema();
    }

    ServerSource node = node_source();
    version[0] = 0;

    if ((source.needs_node && !get(&node, NULL)) || !get(&source, language)) {
        printf("%s: its server can't be installed\n", language->name);
        return false;
    }

    char installed[sizeof version];
    snprintf(installed, sizeof installed, "%s", version);
    // It is the newest one now, so there is nothing more to get.
    download_server(&source, downloaded);
    CHECK(!failed && !*version);
    Buffer *text = buffer_new(strdup(code), strlen(code));
    server = server_open(NULL, path, text);
    bool found = wait_for(has_problem, 30);
    size_t count;
    const Problem *problems = server_problems(server, path, &count);
    printf("%s: %s %s, %s\n", language->name, source.name, installed, found ? problems[0].message : "FOUND NOTHING");

    if (found && settings && !knows_settings(text)) {
        printf("toml: the schema of the settings doesn't work\n");
        found = false;
    }

    server_close(server);
    buffer_free(text);

    return found;
}

int main(int count, char **arguments) {
    static const char *const mistakes[][2] = {
        {"a.json", "{\"a\": tru}\n"},
        {"a.svelte", "<script lang=\"ts\">\n    const a: number = \"x\";\n</script>\n\n{#if a}\n    <p>{a}</p>\n{/if}\n"},
        {"a.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\"><circel r=\"5\"/></svg>\n"},
        {"a.toml", SCHEMA_LINE "theme = \"drak\"\n"},
        {"a.ts", "const a: number = \"x\";\nexport { a };\n"},
    };
    CHECK(count > 2);
    use_languages(arguments[1]);

    for (size_t i = 0; i < sizeof mistakes / sizeof *mistakes; i++) {
        if (strcmp(mistakes[i][0], arguments[2]) == 0) {
            CHECK(check(mistakes[i][0], mistakes[i][1]));
            return 0;
        }
    }

    // clangd comes with the developer tools, but it has to work without them too.
    ServerSource source;
    const Language *language = language_for(arguments[2]);
    CHECK(language && language_server_source(language, &source) && get(&source, language));
    printf("%s: %s %s, it starts\n", language->name, source.name, version);
}
