#include "examples.h"

#include "language/server/download.h"
#include "language/server/server.h"
#include "language/server/trial.h"

#include <CoreFoundation/CoreFoundation.h>

void platform_redraw(void) {
}

// These tests have time limits of their own, so they need no timers.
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

static void write_file(const char *name, const char *text) {
    char place[PATH_MAX];
    snprintf(place, sizeof place, "%s/%s", getenv("HOME"), name);
    FILE *file = fopen(place, "w");
    CHECK(file && fputs(text, file) >= 0 && fclose(file) == 0);
}

// The servers find the schema by the line at the top of the file.
static void copy_schema(void) {
    size_t length;
    char *text = read_file("build/generated/settings.schema.json", &length);
    write_file("settings.schema.json", text);
    free(text);
}

typedef struct {
    const char *name;
    const char *code;
    const char *typed; // With a | where the cursor is. NULL if suggestions aren't checked.
    const char *label;
    const char *inserted;
} Sample;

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

static bool suggests_in(Buffer *text, const Sample *sample) {
    char code[256];
    size_t offset = strcspn(sample->typed, "|");
    snprintf(code, sizeof code, "%.*s%s", (int)offset, sample->typed, sample->typed + offset + 1);
    replace_text(text, code);

    // Some servers answer before they have read the project.
    for (double end = platform_time() + 30; platform_time() < end;) {
        if (suggests(offset, sample->label, sample->inserted)) {
            return true;
        }

        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.5, false);
    }

    return false;
}

static bool get_needs(const Language *language) {
    ServerSource need;

    for (int i = 0; language_server_need(language, i, &need); i++) {
        if (!get(&need, NULL)) {
            return false;
        }
    }

    return true;
}

static bool check(const Sample *sample) {
    const char *code = sample->code;
    snprintf(path, sizeof path, "%s/%s", getenv("HOME"), sample->name);
    write_file(sample->name, code);
    const Language *language = language_for(path);
    ServerSource source;
    CHECK(language && language_server_source(language, &source));
    bool settings = strcmp(language->name, "toml") == 0;
    copy_schema();

    ServerSource node = node_source();
    version[0] = 0;

    if ((source.needs_node && !get(&node, NULL)) || !get_needs(language) || !get(&source, language)) {
        printf("%s: its server can't be installed\n", language->name);
        return false;
    }

    char installed[sizeof version];
    snprintf(installed, sizeof installed, "%s", version);
    // This version is the newest, so there is nothing more to get.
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

    if (found && sample->typed && !suggests_in(text, sample)) {
        printf("%s: it doesn't suggest %s\n", language->name, sample->label);
        found = false;
    }

    server_close(server);
    buffer_free(text);

    return found;
}

int main(int count, char **arguments) {
    static const Sample samples[] = {
        {"a.css", "p { color: }\n", "p { align-c| }\n", "align-content", "align-content: ;"},
        {"a.fish", "if true\n    echo a\n", "function greet\nend\ngre|\n", "greet", "greet"},
        {"a.go", "package main\n\nfunc main() { var a int = \"x\" }\n",
         "package main\n\nimport \"os\"\n\nfunc main() { os.Getw| }\n", "Getwd", "Getwd"},
        {"a.html", "<style>p { color }</style>\n", "<div cla|></div>\n", "class", "class=\"\""},
        {"a.js", "const a = ;\n", "const box = { size: 1 };\nbox.si|\n", "size", "size"},
        {"a.json", "{\"a\": tru}\n", NULL, NULL, NULL},
        {"a.jsx", "const a = <p>;\n", "const box = { size: 1 };\nconst a = <p>{box.si|}</p>;\n", "size", "size"},
        {"a.md", "[a][nothing]\n", "# One\n\n## Two\n\n[a](#tw|)\n", "Two", "two"},
        {"a.py", "a: int = \"x\"\n", "import os\nos.getcw|\n", "getcwd", "getcwd"},
        {"a.rs", "fn main() {\n    let a: i32 = \"x\";\n}\n",
         "struct Box { size: i32 }\nfn main() {\n    let b = Box { size: 1 };\n    b.si|\n}\n", "size", "size"},
        {"lone.rs", "fn main() {\n    let a: i32 = \"x\";\n}\n", "fn main() {\n    let a = vec![1];\n    a.is_emp|\n}\n",
         "is_empty", "is_empty"},
        {"a.sh", "#!/bin/bash\ncp $1 b\n", "#!/bin/bash\ngreet() { :; }\ngre|\n", "greet", "greet"},
        {"a.svelte", "<script lang=\"ts\">\n    const a: number = \"x\";\n</script>\n\n{#if a}\n    <p>{a}</p>\n{/if}\n", NULL, NULL, NULL},
        {"a.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\"><circel r=\"5\"/></svg>\n", NULL, NULL, NULL},
        {"a.toml", SCHEMA_LINE "theme = \"drak\"\n", NULL, NULL, NULL},
        {"a.ts", "const a: number = \"x\";\nexport { a };\n", NULL, NULL, NULL},
        {"a.tsx", "export const a: number = \"x\";\n", "const box = { size: 1 };\nexport const a = <p>{box.si|}</p>;\n",
         "size", "size"},
        {"a.yaml", "a: [1\n", "# yaml-language-server: $schema=./settings.schema.json\nfont_s|\n", "font_size",
         "font_size: 13"},
    };
    CHECK(count > 2);
    // Rust finds its tools by the home folder, which is about to change.
    char rustup[PATH_MAX];
    snprintf(rustup, sizeof rustup, "%s/.rustup", getenv("HOME"));
    CHECK(setenv("RUSTUP_HOME", rustup, 0) == 0);
    use_languages(arguments[1]);
    write_file("go.mod", "module a\n\ngo 1.21\n");

    if (strcmp(arguments[2], "lone.rs") != 0) {
        write_file("Cargo.toml", "[package]\nname = \"a\"\nedition = \"2021\"\n\n[[bin]]\nname = \"a\"\npath = \"a.rs\"\n");
    }

    for (size_t i = 0; i < sizeof samples / sizeof *samples; i++) {
        if (strcmp(samples[i].name, arguments[2]) == 0) {
            CHECK(check(&samples[i]));
            return 0;
        }
    }

    // clangd comes with the developer tools, but Swan's own download has to work without them too.
    ServerSource source;
    const Language *language = language_for(arguments[2]);
    CHECK(language && language_server_source(language, &source) && get(&source, language));
    printf("%s: %s %s, it starts\n", language->name, source.name, version);
}
