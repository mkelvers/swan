#include "examples.h"

#include "language/server/server.h"

#include <CoreFoundation/CoreFoundation.h>
#include <signal.h>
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

static void found_references(const Reference *places, size_t count, bool private) {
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
    CHECK(server_has_project(server));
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

// The same without anything that tells clangd which files there are.
static void test_clangd_alone(void) {
    static const char code[] = "#include \"in/one.h\"\nint one(void) { return 1; }\n";
    static const char header[] = "#include <stdio.h>\nint one(void);\n";
    static const char other[] = "#include <in/one.h>\n\nint two(void) { return one() + one(); }\n";
    char folder[PATH_MAX];
    CHECK(realpath(getenv("HOME"), folder) && strlen(folder) + sizeof "/alone/in/one.h" < sizeof folder);
    strcat(folder, "/alone");
    char inner[PATH_MAX];
    char header_path[PATH_MAX];
    char other_path[PATH_MAX];
    char option[PATH_MAX];
    snprintf(inner, sizeof inner, "%s/in", folder);
    snprintf(header_path, sizeof header_path, "%s/in/one.h", folder);
    snprintf(other_path, sizeof other_path, "%s/two.c", folder);
    snprintf(open_path, sizeof open_path, "%s/one.c", folder);
    snprintf(option, sizeof option, "-I%s", folder);
    CHECK(mkdir(folder, 0700) == 0 && mkdir(inner, 0700) == 0);
    write_text(inner, "one.h", header);
    write_text(folder, "one.c", code);
    write_text(folder, "two.c", other);
    Buffer *text = buffer_new(strdup(code), sizeof code - 1);
    server = server_open(NULL, open_path, text);
    CHECK(server_wants_headers(server));
    server_use_headers(server, (const char *const[]){option}, 1);
    size_t one = (size_t)(strstr(code, "one(") - code);
    const ServerFile files[] = {{header_path, header, sizeof header - 1, {0}}, {other_path, other, sizeof other - 1, {0}}};
    replied = false;

    // It only has to start first. Then the first answer is complete.
    for (int i = 0; i < 100 && !server_search_references(server, open_path, one, files, 2, found_references); i++) {
        wait_for(has_reply, 0.1);
    }

    CHECK(wait_for(has_reply, 20) && strcmp(reply, "one.h!:1 one.c!:1 two.c:2 two.c:2 ") == 0);
    server_close(server);
    buffer_free(text);
}

int main(int count, char **arguments) {
    CHECK(count > 1);
    use_languages(arguments[1]);
    test_programs();
    test_clangd();
    test_clangd_project();
    test_clangd_alone();
    printf("programs: passed\n");
}
