#include "examples.h"

#include "language/server/download.h"
#include "language/server/node.h"
#include "language/server/server.h"

#include <CoreFoundation/CoreFoundation.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/stat.h>

void platform_redraw(void) {
}

void platform_background(void (*work)(void *), void (*done)(void *), void *context) {
    work(context);
    done(context);
}

typedef struct {
    char text[1 << 20];
    size_t length;
    int ended;
} Heard;

static Heard heard;

static void hear(void *context, const char *bytes, size_t length) {
    CHECK(context == &heard && heard.length + length <= sizeof heard.text);
    memcpy(heard.text + heard.length, bytes, length);
    heard.length += length;
}

static void hear_end(void *context) {
    CHECK(context == &heard);
    heard.ended++;
}

static bool heard_all(void) {
    return heard.length == sizeof heard.text;
}

static bool heard_end(void) {
    return heard.ended;
}

static bool wait_for(bool (*condition)(void), double seconds) {
    for (double end = platform_time() + seconds; !condition() && platform_time() < end;) {
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, true);
    }

    return condition();
}

static bool never(void) {
    return false;
}

static PlatformProcess *run(const char *script) {
    heard = (Heard){0};

    return platform_start((const char *const[]){"sh", "-c", script, NULL}, "/", hear, hear_end, &heard);
}

static void test_programs(void) {
    CHECK(!platform_start((const char *const[]){"no-such-program", NULL}, "/", hear, hear_end, &heard));

    // Far more than a pipe holds, so both directions have to move at once.
    PlatformProcess *echo = run("cat");
    CHECK(echo);
    char *bytes = malloc(sizeof heard.text);
    memset(bytes, 'x', sizeof heard.text);
    platform_send(echo, bytes, sizeof heard.text);
    CHECK(wait_for(heard_all, 20) && !heard.ended);
    platform_stop(echo);

    CHECK(run("pwd; exit 3") && wait_for(heard_end, 20));
    CHECK(heard.ended == 1 && heard.length == 2 && memcmp(heard.text, "/\n", 2) == 0);

    // A program that closed its input must not end Swan.
    PlatformProcess *deaf = run("exec 0<&-; sleep 0.3");
    bytes = malloc(100000);
    memset(bytes, 'x', 100000);
    platform_send(deaf, bytes, 100000);
    CHECK(wait_for(heard_end, 20));

    // What was sent still arrives, and one that ignores its closed input is ended after a while.
    char script[PATH_MAX + 100];
    snprintf(script, sizeof script, "read line; echo $$ > '%s/said'; exec sleep 100", getenv("HOME"));
    PlatformProcess *stubborn = run(script);
    platform_send(stubborn, strdup("hello\n"), 6);
    platform_stop(stubborn);
    wait_for(never, 2.5);
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/said", getenv("HOME"));
    size_t length;
    char *said = read_file(path, &length);
    CHECK(length > 1 && kill(atoi(said), 0) != 0 && heard.ended == 0);
    free(said);
}

static Server *server;
static char open_path[PATH_MAX];

static bool has_problems(void) {
    size_t count;
    const Problem *problems = server_problems(server, open_path, &count);

    return count > 0 && strstr(problems[0].message, "studio.h") && problems[0].start == 9 && problems[0].end == 19;
}

static bool has_none(void) {
    size_t count;
    server_problems(server, open_path, &count);

    return count == 0;
}

static bool answered;

static void suggested(void) {
    answered = true;
}

static bool has_suggestions(void) {
    return answered;
}

static char reply[4096];
static bool replied;

static void described(const char *description, bool markdown) {
    replied = true;
    snprintf(reply, sizeof reply, "%s", description ? description : "");
}

static void defined(const char *path, Position start, Position end) {
    replied = true;
    snprintf(reply, sizeof reply, "%s:%zu:%zu-%zu:%zu", path ? path : "", start.line, start.unit, end.line, end.unit);
}

static void found_uses(const Use *uses, size_t count) {
    replied = true;
    *reply = 0;

    for (size_t i = 0; i < count; i++) {
        size_t length = strlen(reply);
        snprintf(reply + length, sizeof reply - length, "%zu-%zu ", uses[i].start, uses[i].end);
    }
}

static void found_references(const Reference *places, size_t count) {
    replied = count == 4;
    *reply = 0;

    for (size_t i = 0; i < count; i++) {
        size_t length = strlen(reply);
        snprintf(reply + length, sizeof reply - length, "%s%s:%zu ", strrchr(places[i].path, '/') + 1,
                 places[i].declaration ? "!" : "", places[i].start.line);
    }
}

static bool has_reply(void) {
    return replied;
}

// Uses the real server that comes with the developer tools.
static void test_clangd(void) {
    static const char code[] = "#include <studio.h>\n\nint main(void)\n{\n    printf(\"Hello\\n\");\n    return 0;\n}\n";
    snprintf(open_path, sizeof open_path, "%s/swan.c", getenv("HOME"));
    Buffer *text = buffer_new(strdup(code), sizeof code - 1);
    server = server_open(NULL, open_path, text);
    CHECK(wait_for(has_problems, 30));
    buffer_replace(text, 12, 13, "", 0);
    server_update(server, text);
    CHECK(wait_for(has_none, 30));

    static const char more[] = "typedef struct { int width; int height; } Size;\nint f(Size size) {\n    return size.\n}\n";
    buffer_replace(text, 0, buffer_length(text), more, sizeof more - 1);
    server_update(server, text);
    CHECK(server_suggest(server, sizeof more - 4, '.', suggested) && wait_for(has_suggestions, 10));
    size_t count;
    bool incomplete;
    const Suggestion *suggestions = server_suggestions(server, &count, &incomplete);
    CHECK(count == 2 && strcmp(suggestions[0].label, "height") == 0 && strcmp(suggestions[0].detail, "int") == 0);

    static const char last[] = "#include <stdio.h>\nint one;\nint f(void) { return one + puts(\"\"); }\n";
    buffer_replace(text, 0, buffer_length(text), last, sizeof last - 1);
    server_update(server, text);
    size_t one = (size_t)(strstr(last, "one +") - last);
    CHECK(server_describe(server, open_path, one, described) && wait_for(has_reply, 10));
    CHECK(strstr(reply, "variable `one`") && strstr(reply, "int one"));
    replied = false;
    CHECK(server_define(server, open_path, one, defined) && wait_for(has_reply, 10));
    CHECK(strstr(reply, "/swan.c:1:4-1:7"));
    replied = false;
    CHECK(server_find_uses(server, open_path, one, found_uses) && wait_for(has_reply, 10));
    char uses[64];
    snprintf(uses, sizeof uses, "23-26 %zu-%zu ", one, one + 3);
    CHECK(strcmp(reply, uses) == 0);
    replied = false;
    CHECK(server_define(server, open_path, 12, defined) && wait_for(has_reply, 10));
    CHECK(strstr(reply, "stdio.h:0:0"));
    replied = false;
    CHECK(server_define(server, open_path, one + 6, defined) && wait_for(has_reply, 10));
    CHECK(strstr(reply, "stdio.h:"));

    // From there it goes on to the next file.
    char header[PATH_MAX];
    snprintf(header, sizeof header, "%.*s", (int)strcspn(reply, ":"), reply);
    size_t length;
    char *bytes = read_file(header, &length);
    Buffer *shown = buffer_new(bytes, length);
    size_t include = 0;
    char around[16];

    while (buffer_read(shown, include, 11, around) == 11 && memcmp(around, "\n#include <", 11) != 0) {
        include++;
    }

    server = server_open(server, header, shown);
    replied = false;
    CHECK(server_define(server, header, include + 14, defined) && wait_for(has_reply, 10));
    CHECK(strstr(reply, ".h:") && strncmp(reply, header, strlen(header)) != 0);
    buffer_free(shown);
    server_close(server);
    buffer_free(text);
}

static void write_text(const char *folder, const char *name, const char *text) {
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *file = fopen(path, "w");
    CHECK(file && fputs(text, file) >= 0 && fclose(file) == 0);
}

// Finds what is used in files that were never open, once clangd has read the whole project.
static void test_clangd_project(void) {
    static const char code[] = "#include \"one.h\"\nint one(void) { return 1; }\n";
    char folder[PATH_MAX];
    // clangd follows links, such as the one that temporary folders are behind.
    CHECK(realpath(getenv("HOME"), folder) && strlen(folder) + sizeof "/project" < sizeof folder);
    strcat(folder, "/project");
    CHECK(mkdir(folder, 0700) == 0);
    write_text(folder, "one.h", "int one(void);\n");
    write_text(folder, "one.c", code);
    write_text(folder, "two.c", "#include \"one.h\"\n\nint two(void) { return one() + one(); }\n");
    char commands[3 * PATH_MAX];
    snprintf(commands, sizeof commands,
             "[{\"directory\":\"%s\",\"file\":\"one.c\",\"command\":\"clang -c one.c\"},"
             "{\"directory\":\"%s\",\"file\":\"two.c\",\"command\":\"clang -c two.c\"}]",
             folder, folder);
    write_text(folder, "compile_commands.json", commands);
    snprintf(open_path, sizeof open_path, "%s/one.c", folder);
    Buffer *text = buffer_new(strdup(code), sizeof code - 1);
    server = server_open(NULL, open_path, text);
    CHECK(!server_missing_project(server));
    size_t one = (size_t)(strstr(code, "one(") - code);
    replied = false;

    for (int i = 0; i < 100 && !replied; i++) {
        server_find_references(server, open_path, one, found_references);
        wait_for(has_reply, 0.3);
    }

    CHECK(replied && strcmp(reply, "one.c!:1 one.h!:0 two.c:2 two.c:2 ") == 0);
    server_close(server);
    buffer_free(text);
}

static const char *download_error;

static void remember_error(const char *error) {
    static char copy[ERROR_LIMIT];
    snprintf(copy, sizeof copy, "%s", error ? error : "");
    download_error = error ? copy : NULL;
}

static void downloaded(const ServerSource *source, const char *error) {
    CHECK(strcmp(source->version, "1") == 0 && !source->package);
    remember_error(error);
}

static void package_downloaded(const ServerSource *source, const char *error) {
    CHECK(source->package);
    remember_error(error);
}

static void shell(const char *command) {
    CHECK(platform_run((const char *const[]){"sh", "-c", command, NULL}));
}

// Each language has a server of its own name that is wrong in one way.
static void check_downloads(void) {
    shell("set -e; cd \"$HOME\"; mkdir -p .swan made/bin; printf '#!/bin/sh\\necho works\\n' > made/bin/tool;"
          "chmod +x made/bin/tool; tar -czf good.tar.gz made; (cd made && zip -qr ../good.zip .);"
          "gzip -c made/bin/tool > alone.gz; cp made/bin/tool plain; echo broken > broken.tar.gz;"
          "add() { [ $4 ] && sum=$4 || sum=$(shasum -a 256 $2 | cut -c 1-64);"
          "printf '[language.%s]\\nfiles = [\"*.%s\"]\\nserver = \"%s\"\\ngrammar = { git = \"nowhere\" }\\n' $1 $1 $1;"
          "printf '[server.%s]\\nversion = \"1\"\\nrun = [\"no-such-%s\"]\\n' $1 $1;"
          "for system in mac-arm64 mac-x64; do printf '[server.%s.download.%s]\\nurl = \"file://%s\"\\n' $1 $system \"$HOME/$2\";"
          "printf 'sha256 = \"%s\"\\n' $sum; [ -z $3 ] || printf 'program = \"%s\"\\n' $3; done; };"
          "zeros=$(printf '%064d' 0);"
          "{ add tar good.tar.gz made/bin/tool; add zip good.zip bin/tool; add gz alone.gz; add plain plain;"
          "add changed good.zip bin/tool $zeros; add broken broken.tar.gz tool; add moved good.zip tool;"
          "add gone good.zip bin/tool; add unchecked good.zip bin/tool 123; } > .swan/languages.toml;"
          "sed -i '' '/language.gone/,/language.unchecked/s/good.zip/no-such-file.zip/' .swan/languages.toml;"
          // As if Swan was stopped in the middle.
          "mkdir -p 'Library/Application Support/Swan/Servers/tar-1/made'");

    static const struct {
        const char *file;
        const char *error;
    } cases[] = {
        {"a.tar", NULL},
        {"a.zip", NULL},
        {"a.gz", NULL},
        {"a.plain", NULL},
        {"a.changed", "checksum"},
        {"a.broken", "unpacked"},
        {"a.moved", "isn’t where"},
        {"a.gone", "download failed"},
    };

    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        const Language *language = language_for(cases[i].file);
        ServerSource source;
        ServerCommand command;
        CHECK(language && language_server_source(language, &source) && !server_command(language, &command));
        CHECK(!server_declined(&source));
        decline_server(&source);
        CHECK(server_declined(&source));
        download_error = "no answer";
        download_server(&source, downloaded);
        bool found = server_command(language, &command);

        if (cases[i].error) {
            CHECK(download_error && strstr(download_error, cases[i].error) && !found && server_declined(&source));
            continue;
        }

        CHECK(!download_error && found && !command.script && !server_declined(&source));
        heard = (Heard){0};
        CHECK(platform_start((const char *const[]){command.program, NULL}, "/", hear, hear_end, &heard));
        CHECK(wait_for(heard_end, 20) && strncmp(heard.text, "works\n", heard.length) == 0 && heard.length == 6);
        free_command(&command);
    }

    ServerSource source;
    CHECK(!language_server_source(language_for("a.unchecked"), &source));
    // Nothing is left of those that failed.
    shell("cd \"$HOME/Library/Application Support/Swan/Servers\"; [ \"$(echo *-*)\" = 'gz-1 plain-1 tar-1 zip-1' ]");
}

// A script stands in for Node. As npm, it makes the command of the package "good" and fails for "bad".
static void check_packages(void) {
    static const char *const wrong[] = {"good", "good@latest", "good@^1.2.3", "good@1.2", "../good@1.2.3",
                                        "https://a.b/good@1.2.3", "some/good@1.2.3", "--good@1.2.3", "@1.2.3"};
    char text[8192];
    int length = 0;
#define ADD(name, package)                                                                                             \
    length += snprintf(text + length, sizeof text - (size_t)length,                                                    \
                       "[language.%s]\nfiles = [\"*.%s\"]\nserver = \"%s\"\ngrammar = { git = \"nowhere\" }\n"           \
                       "[server.%s]\nnpm = \"%s\"\nrun = [\"no-such-tool\", \"--stdio\"]\n",                             \
                       name, name, name, name, package)
    ADD("good", "@scope/good@1.2.3");
    ADD("other", "other@1.2.3-beta.4");
    ADD("bad", "bad@1.2.3");

    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        char name[16];
        snprintf(name, sizeof name, "wrong%zu", i);
        ADD(name, wrong[i]);
    }

    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/.swan", getenv("HOME"));
    CHECK(platform_make_folder(path));
    snprintf(path, sizeof path, "%s/.swan/languages.toml", getenv("HOME"));
    FILE *file = fopen(path, "w");
    CHECK(file && fputs(text, file) >= 0 && fclose(file) == 0);
    ServerSource source;

    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        snprintf(path, sizeof path, "a.wrong%zu", i);
        CHECK(language_for(path) && !language_server_source(language_for(path), &source));
    }

    const Language *good = language_for("a.good");
    CHECK(language_server_source(good, &source) && strcmp(source.version, "1.2.3") == 0 && server_needs_node(&source));
    const ServerSource *node = node_source();
    CHECK(node);
    snprintf(path, sizeof path, "%s/Library/Application Support/Swan/Servers/node-%s/%s", getenv("HOME"), node->version,
             node->program);
    CHECK(setenv("NODE", path, 1) == 0);
    shell("mkdir -p \"$(dirname \"$NODE\")\"; cat > \"$NODE\" <<'END'\n#!/bin/sh\n"
          "case $1 in */bin/npm) ;; *) echo \"$(basename \"$1\") $2\"; exit;; esac\n"
          "case \" $* \" in *' install --ignore-scripts '*) ;; *) exit 1;; esac\n"
          "while [ \"$1\" != -- ]; do [ \"$1\" = --prefix ] && folder=$2; shift; done\n"
          "[ $2 != bad@1.2.3 ] || exit 1\nmkdir -p \"$folder/node_modules/.bin\"\n"
          "[ $2 = other@1.2.3-beta.4 ] || { echo > \"$folder/node_modules/.bin/no-such-tool\";"
          "chmod +x \"$folder/node_modules/.bin/no-such-tool\"; }\nEND\nchmod +x \"$NODE\"");
    CHECK(!server_needs_node(&source));
    download_error = "no answer";
    download_server(&source, package_downloaded);
    CHECK(!download_error);

    // Node runs its command, with the arguments after it.
    ServerCommand command;
    CHECK(server_command(good, &command) && strcmp(command.program, path) == 0 && command.script);
    heard = (Heard){0};
    CHECK(platform_start((const char *const[]){command.program, command.script, "--stdio", NULL}, "/", hear, hear_end,
                         &heard));
    CHECK(wait_for(heard_end, 20) && strncmp(heard.text, "no-such-tool --stdio\n", 21) == 0);
    free_command(&command);

    CHECK(language_server_source(language_for("a.other"), &source));
    download_server(&source, package_downloaded);
    CHECK(download_error && strstr(download_error, "doesn’t have the command"));
    CHECK(language_server_source(language_for("a.bad"), &source));
    download_server(&source, package_downloaded);
    CHECK(download_error && strstr(download_error, "npm couldn’t install it"));
    CHECK(!server_command(language_for("a.bad"), &command) && !command.program && !command.script);
}

// Swan reads languages.toml once, so each of these needs a Swan of its own.
static void test_downloads(const char *folder, const char *name, void (*check)(void)) {
    char home[PATH_MAX];
    snprintf(home, sizeof home, "%s/%s", folder, name);
    CHECK(mkdir(home, 0700) == 0);
    pid_t child = fork();
    CHECK(child >= 0);

    if (child == 0) {
        CHECK(setenv("HOME", home, 1) == 0);
        check();
        _exit(0);
    }

    int result;
    CHECK(waitpid(child, &result, 0) == child && result == 0);
}

int main(int count, char **arguments) {
    CHECK(count > 1);
    test_downloads(arguments[1], "downloads", check_downloads);
    test_downloads(arguments[1], "packages", check_packages);
    use_languages(arguments[1]);
    test_programs();
    test_clangd();
    test_clangd_project();
    printf("programs: passed\n");
}
