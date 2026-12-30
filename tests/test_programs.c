#include "examples.h"

#include "language/server/download.h"
#include "language/server/fetch.h"
#include "language/server/releases.h"
#include "language/server/server.h"
#include "language/server/trial.h"

#include <CoreFoundation/CoreFoundation.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <time.h>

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

static void found_references(ReferenceList list, bool private) {
    replied = list.count == 4;
    *reply = 0;

    for (size_t i = 0; i < list.count; i++) {
        const Reference *place = &list.places[i];
        size_t length = strlen(reply);
        snprintf(reply + length, sizeof reply - length, "%s%s:%zu ", strrchr(place->path, '/') + 1,
                 place->declaration ? "!" : "", place->start.line);
    }

    free_references(&list);
}

static bool has_reply(void) {
    return replied;
}

static char *load(const char *path, size_t *length, FileStamp *stamp) {
    *stamp = platform_stamp(path);

    return read_file(path, length);
}

static void searched(ReferenceList list, SearchState state) {
    if (state == SEARCH_DONE) {
        found_references(list, false);
        replied = true;
    } else {
        free_references(&list);
    }
}

// The server has to start first.
static void search_in(size_t offset, const ServerFile *files, size_t count) {
    replied = false;

    for (int i = 0; i < 100 && !server_search_references(server, open_path, offset, (ReferenceSearch){load, searched});
         i++) {
        wait_for(has_reply, 0.1);
    }

    CHECK(server_search_in(server, files, count, false) && wait_for(has_reply, 20));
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

static size_t use_count;

static void count_references(ReferenceList list, bool private) {
    use_count = list.count;
    replied = true;
    free_references(&list);
}

// By itself, clangd stops at 1,000 and says nothing about the rest.
static void test_clangd_many(void) {
    enum { USES = 1500 };
    static const char begin[] = "int many;\nint sum(void) {\n    return 0";
    static const char use[] = "\n        + many";
    static const char end[] = ";\n}\n";
    size_t length = sizeof begin - 1 + USES * (sizeof use - 1) + sizeof end - 1;
    char *code = malloc(length + 1);
    CHECK(code);
    char *next = stpcpy(code, begin);

    for (int i = 0; i < USES; i++) {
        next = stpcpy(next, use);
    }

    strcpy(next, end);
    // Through a link, clangd would name the file twice.
    CHECK(realpath(getenv("HOME"), open_path) && strlen(open_path) + sizeof "/many.c" <= sizeof open_path);
    strcat(open_path, "/many.c");
    Buffer *text = buffer_new(code, length);
    server = server_open(NULL, open_path, text);
    replied = false;

    // The server has to start first.
    for (int i = 0; i < 100 && !server_find_references(server, open_path, 4, count_references); i++) {
        wait_for(has_reply, 0.1);
    }

    CHECK(wait_for(has_reply, 20) && use_count == USES + 1);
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
    const ServerFile files[] = {{header_path, platform_stamp(header_path)}, {other_path, platform_stamp(other_path)}};
    search_in(one, files, 2);
    CHECK(strcmp(reply, "one.h!:1 one.c!:1 two.c:2 two.c:2 ") == 0);

    // A changed file is read again.
    write_text(folder, "two.c", "#include <in/one.h>\n\n\nint two(void) { return one(); }\n");
    const ServerFile changed[] = {files[0], {other_path, platform_stamp(other_path)}};
    search_in(one, changed, 2);
    CHECK(strcmp(reply, "one.h!:1 one.c!:1 two.c:3 ") == 0);
    write_text(folder, "two.c", other);
    server_close(server);

    // It can also read them before it is asked, and then knows them without opening any.
    server = server_open(NULL, open_path, text);
    server_use_headers(server, (const char *const[]){option}, 1);
    const ServerFile again[] = {files[0], {other_path, platform_stamp(other_path)}};
    server_read_ahead(server, again, 2);
    replied = false;

    for (int i = 0; i < 200 && !replied; i++) {
        server_find_references(server, open_path, one, found_references);
        wait_for(has_reply, 0.1);
    }

    CHECK(replied && strcmp(reply, "one.h!:1 one.c!:1 two.c:2 two.c:2 ") == 0);
    server_close(server);

    // Once the folder of the header is known, a file that was read without it is read again.
    char three_path[PATH_MAX];
    snprintf(three_path, sizeof three_path, "%s/three.c", folder);
    write_text(folder, "three.c", "#include <in/one.h>\n\nint three(void) { return one() + one(); }\n");
    const ServerFile lost[] = {{three_path, platform_stamp(three_path)}};
    server = server_open(NULL, open_path, text);
    server_use_headers(server, NULL, 0);
    search_in(one, lost, 1);
    server_use_headers(server, (const char *const[]){option}, 1);
    search_in(one, lost, 1);
    CHECK(strstr(reply, "three.c:2 three.c:2 "));
    server_close(server);
    buffer_free(text);
}

static bool has_any(void) {
    size_t count;
    server_problems(server, open_path, &count);

    return count > 0;
}

// clangd reads both kinds of files, and has to know which one it has.
static void test_clangd_objc(void) {
    static const char c[] = "#include \"shape.h\"\nint size(void) { int id = LIMIT; return id; }\n";
    static const char objc[] = "#import <Foundation/Foundation.h>\n#import \"shape.h\"\n\n@interface Shape : NSObject\n"
                               "@property(weak) id parent;\n@end\n\n@implementation Shape\n"
                               "- (NSNumber *)limit {\n    return @(LIMIT);\n}\n@end\n";
    char folder[PATH_MAX];
    char inner[PATH_MAX];
    char option[PATH_MAX];
    CHECK(realpath(getenv("HOME"), folder) && strlen(folder) + sizeof "/objc/in/shape.h" < sizeof folder);
    strcat(folder, "/objc");
    snprintf(inner, sizeof inner, "%s/in", folder);
    snprintf(option, sizeof option, "-I%s", inner);
    CHECK(mkdir(folder, 0700) == 0 && mkdir(inner, 0700) == 0);
    write_text(inner, "shape.h", "#define LIMIT 3\n");
    write_text(folder, "one.c", c);
    write_text(folder, "two.m", objc);

    snprintf(open_path, sizeof open_path, "%s/one.c", folder);
    Buffer *text = buffer_new(strdup(c), sizeof c - 1);
    server = server_open(NULL, open_path, text);
    CHECK(server_wants_headers(server));
    server_use_headers(server, (const char *const[]){option}, 1);
    CHECK(!wait_for(has_any, 3));
    buffer_free(text);

    snprintf(open_path, sizeof open_path, "%s/two.m", folder);
    text = buffer_new(strdup(objc), sizeof objc - 1);
    CHECK(server_open(server, open_path, text) == server && server_wants_headers(server));
    size_t limit = (size_t)(strstr(objc, "LIMIT") - objc);
    replied = false;

    for (int i = 0; i < 200 && !(replied && strstr(reply, "shape.h")); i++) {
        server_define(server, open_path, limit, defined);
        wait_for(has_reply, 0.1);
    }

    CHECK(strstr(reply, "in/shape.h:0:8"));
    CHECK(!wait_for(has_any, 1));

    // A mistake in it shows that clangd did read it.
    static const char wrong[] = "[NSObject nothing]";
    size_t place = (size_t)(strstr(objc, "@(LIMIT)") - objc);
    buffer_replace(text, place, place + strlen("@(LIMIT)"), wrong, sizeof wrong - 1);
    server_update(server, text);
    CHECK(wait_for(has_any, 30));
    server_close(server);
    buffer_free(text);
}

static void open_header(const char *folder, const char *name) {
    snprintf(open_path, sizeof open_path, "%s/%s", folder, name);
    size_t length;
    char *bytes = read_file(open_path, &length);
    Buffer *text = buffer_new(bytes, length);
    server = server_open(server, open_path, text);
    buffer_free(text);
}

// clangd can't tell what a header is in, so it has to hear that from Swan. What is only C has no mistakes either.
static void test_clangd_headers(void) {
    static const char view[] = "#import <Foundation/Foundation.h>\n@interface View : NSObject\n"
                               "@property(weak) id parent;\n@end\nint shared(void);\n";
    static const char use[] = "#import \"view.h\"\nint shared(void) { return 1; }\nint two(void) { return shared() + shared(); }\n";
    static const char *const right[][2] = {
        {"view.h", view},
        {"window.h", "#import \"view.h\"\nView *window_view(void);\n"},
        {"menus.h", "#import <Foundation/Foundation.h>\nvoid build_menus(void);\n"},
        {"both.h", "#ifdef __OBJC__\n@class NSString;\n#else\ntypedef struct NSString NSString;\n#endif\nint of(NSString *a);\n"},
        {"plain.h", "#include \"types.h\"\nstruct user { int id; };\nNumber find(struct user *self, int in);\n"},
        {"types.h", "typedef int Number;\n"},
    };
    char folder[PATH_MAX];
    CHECK(realpath(getenv("HOME"), folder) && strlen(folder) + sizeof "/headers/window.h" < sizeof folder);
    strcat(folder, "/headers");
    CHECK(mkdir(folder, 0700) == 0);
    write_text(folder, "use.m", use);
    write_text(folder, "wrong.h", "@class A;\nB *one(void);\n");
    write_text(folder, "wrong_plain.h", "B *one(void);\n");

    for (size_t i = 0; i < sizeof right / sizeof *right; i++) {
        write_text(folder, right[i][0], right[i][1]);
    }

    char option[PATH_MAX];
    snprintf(option, sizeof option, "-I%s", folder);
    server = NULL;
    open_header(folder, "wrong.h");
    server_use_headers(server, (const char *const[]){option}, 1);
    CHECK(wait_for(has_any, 30));

    for (size_t i = 0; i < sizeof right / sizeof *right; i++) {
        open_header(folder, right[i][0]);

        if (wait_for(has_any, 1.5)) {
            size_t count;
            fprintf(stderr, "%s: %s\n", right[i][0], server_problems(server, open_path, &count)->message);
            CHECK(!"no mistake");
        }
    }

    open_header(folder, "wrong_plain.h");
    CHECK(wait_for(has_any, 30));

    // It is also read as Objective-C while it isn't the open file.
    char header_path[PATH_MAX];
    snprintf(header_path, sizeof header_path, "%s/view.h", folder);
    open_header(folder, "use.m");
    const ServerFile files[] = {{header_path, platform_stamp(header_path)}};
    size_t shared = (size_t)(strstr(use, "shared") - use);
    search_in(shared, files, 1);
    CHECK(strcmp(reply, "use.m!:1 use.m:2 use.m:2 view.h!:4 ") == 0);
    server_close(server);
}

static char download_error[1000];
static char new_version[64];

static void downloaded(const ServerSource *source, const char *version, const char *error) {
    CHECK(!version || !error);
    snprintf(download_error, sizeof download_error, "%s", error ? error : "");
    snprintf(new_version, sizeof new_version, "%s", version ? version : "");
}

static void shell(const char *command) {
    CHECK(platform_run((const char *const[]){"sh", "-c", command, NULL}));
}

static void refuse(int connection) {
    static const struct {
        const char *page;
        const char *status;
        const char *headers;
        const char *body;
    } answers[] = {
        {"/limited", "403 rate limit exceeded", "X-RateLimit-Remaining: 0\r\nX-RateLimit-Reset: %lld\r\n",
         "{\"message\":\"API rate limit exceeded for 192.0.2.1. (But here's the good news: Authenticated requests get a "
         "higher rate limit. Check out the documentation for more details.)\",\"documentation_url\":\"x\"}"},
        {"/last", "404 Not Found", "X-RateLimit-Remaining: 0\r\nX-RateLimit-Reset: %lld\r\n", "{\"message\":\"Not Found\"}"},
        {"/busy", "429 Too Many Requests", "X-RateLimit-Remaining: 0\r\nRetry-After: 1800\r\n", "{\"error\":\"Slow down\"}"},
        {"/endless", "503 Service Unavailable", "Retry-After: 9223372036854775807\r\n", ""},
        {"/text", "404 Not Found", "", "not found:\n\tno such\xff module\n"},
        {"/gone", "410 Gone", "Retry-After: 1800\r\n", "{\"message\":null,\"error\":\"No\\u009b more\"}"},
        {"/word", "404 Not Found", "", "\"Not Found\""},
        {"/page", "502 Bad Gateway", "", "<html><body>Bad gateway</body></html>"},
    };
    char request[4096] = {0};
    CHECK(read(connection, request, sizeof request - 1) > 0);

    for (size_t i = 0; i < sizeof answers / sizeof *answers; i++) {
        if (strstr(request, answers[i].page)) {
            dprintf(connection, "HTTP/1.1 %s\r\n", answers[i].status);
            dprintf(connection, answers[i].headers, (long long)time(NULL) + 1800);
            dprintf(connection, "Content-Length: %zu\r\nConnection: close\r\n\r\n%s", strlen(answers[i].body), answers[i].body);
        }
    }
}

static pid_t start_website(int *port) {
    int door = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t size = sizeof address;
    CHECK(door >= 0 && bind(door, (struct sockaddr *)&address, size) == 0 && listen(door, 8) == 0);
    CHECK(getsockname(door, (struct sockaddr *)&address, &size) == 0);
    *port = ntohs(address.sin_port);
    pid_t website = fork();
    CHECK(website >= 0);

    if (website == 0) {
        for (int connection; (connection = accept(door, NULL, NULL)) >= 0; close(connection)) {
            refuse(connection);
        }

        _exit(1);
    }

    close(door);

    return website;
}

static void test_refusals(void) {
    int port;
    pid_t website = start_website(&port);
    char host[32];
    char file[PATH_MAX];
    snprintf(host, sizeof host, "127.0.0.1:%d", port);
    shell("echo fail-with-body > \"$HOME/.curlrc\"");
    snprintf(file, sizeof file, "%s/answer", getenv("HOME"));
    char until[32];
    char later[32];
    time_t soon = time(NULL) + 1859;
    strftime(until, sizeof until, "until %H:%M", localtime(&soon));

    const struct {
        const char *page;
        const char *says;
        bool again;
    } cases[] = {
        {"limited", " refuses with 403 until ", true},
        {"last", " answered 404: Not Found", false},
        {"busy", " refuses with 429 until ", true},
        {"endless", " answered 503", false},
        {"text", " answered 404: not found: no such\uFFFD module", false},
        {"gone", " answered 410: No more", false},
        {"word", " answered 404: Not Found", false},
        {"page", " answered 502", false},
    };

    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        char url[100];
        snprintf(url, sizeof url, "http://name:secret@%s/%s", host, cases[i].page);
        char *reason = fetch(url, file);
        CHECK(reason && strncmp(reason, host, strlen(host)) == 0);
        const char *rest = reason + strlen(host);
        CHECK(cases[i].again ? strncmp(rest, cases[i].says, strlen(cases[i].says)) == 0 : strcmp(rest, cases[i].says) == 0);

        if (cases[i].again) {
            soon = time(NULL) + 1859;
            strftime(later, sizeof later, "until %H:%M", localtime(&soon));
            CHECK(strstr(rest, until) || strstr(rest, later));
        }

        CHECK(i != 0 || strstr(rest, ": API rate limit exceeded for 192.0.2.1. (But here's the good news: Authenticated "
                                     "requests get a higher rate limit. Check out the documentation for more details.)"));
        CHECK(i != 2 || strstr(rest, ": Slow down"));
        free(reason);
    }

    CHECK(kill(website, SIGKILL) == 0 && waitpid(website, NULL, 0) == website);
    char url[100];
    snprintf(url, sizeof url, "http://%s/", host);
    char *reason = fetch(url, file);
    CHECK(reason && strstr(reason, "connect"));
    free(reason);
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
          "add gone good.zip bin/tool;"
          "printf '[language.silent]\\nfiles = [\"*.silent\"]\\nserver = \"silent\"\\ngrammar = { git = \"nowhere\" }\\n';"
          "printf '[server.silent.download]\\ngithub = \"a/b\"\\nfile = \"c\"\\n'; add unchecked good.zip bin/tool 123; } > .swan/languages.toml;"
          "sed -i '' '/language.gone/,/language.unchecked/s/good.zip/no-such-file.zip/' .swan/languages.toml;"
          // The website of this one can't be reached.
          "echo 'connect-to = \"api.github.com:443:127.0.0.1:1\"' > .curlrc;"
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
        {"a.moved", "doesn’t have the program"},
        {"a.gone", "no-such-file.zip"},
        {"a.silent", "connect"},
    };

    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        const Language *language = language_for(cases[i].file);
        ServerSource source;
        ServerCommand command;
        CHECK(language && language_server_source(language, &source) && !server_command(language, &command));
        strcpy(download_error, "no answer");
        download_server(&source, downloaded);

        if (cases[i].error) {
            CHECK(strstr(download_error, cases[i].error) && !*new_version);
            CHECK(!server_command(language, &command));
            continue;
        }

        // It is only used once somebody has seen that it works.
        CHECK(!*download_error && strcmp(new_version, "1") == 0 && !server_command(language, &command));
        accept_version(&source, new_version);
        CHECK(server_command(language, &command) && !command.script);
        heard = (Heard){0};
        CHECK(platform_start((const char *const[]){command.program, NULL}, "/", hear, hear_end, &heard));
        CHECK(wait_for(heard_end, 20) && strncmp(heard.text, "works\n", heard.length) == 0 && heard.length == 6);
        free_command(&command);

        // There is nothing newer.
        download_server(&source, downloaded);
        CHECK(!*download_error && !*new_version);
    }

    ServerSource source;
    CHECK(!language_server_source(language_for("a.unchecked"), &source));
    // Nothing is left of those that failed.
    shell("cd \"$HOME/Library/Application Support/Swan/Servers\";"
          "[ \"$(echo *)\" = 'gz-1 gz.versions plain-1 plain.versions tar-1 tar.versions zip-1 zip.versions' ]");

    // The one before stays, as another Swan may be running it. Older ones go.
    CHECK(language_server_source(language_for("a.zip"), &source));

    for (const char *version = "2"; *version; version = *version == '2' ? "3" : "") {
        source.version = version;
        download_server(&source, downloaded);
        CHECK(!*download_error && strcmp(new_version, version) == 0);
        accept_version(&source, new_version);
    }

    shell("cd \"$HOME/Library/Application Support/Swan/Servers\"; [ \"$(echo zip-*)\" = 'zip-2 zip-3' ]");
    source.version = "4";
    download_server(&source, downloaded);
    CHECK(strcmp(new_version, "4") == 0);
    reject_version(&source, new_version);
    ServerCommand command;
    CHECK(server_command(language_for("a.zip"), &command) && strstr(command.program, "/zip-3/bin/tool"));
    free_command(&command);
    shell("cd \"$HOME/Library/Application Support/Swan/Servers\"; [ \"$(echo zip-*)\" = 'zip-2 zip-3' ]");

    CHECK(servers_need_check());
    servers_checked();
    CHECK(!servers_need_check());
    shell("echo 1000 > \"$HOME/Library/Application Support/Swan/Servers/checked\"");
    CHECK(servers_need_check());
    shell("echo 99999999999 > \"$HOME/Library/Application Support/Swan/Servers/checked\"");
    CHECK(servers_need_check());
}

static bool trial_answered;
static bool trial_worked;

static void tried(bool works) {
    trial_answered = true;
    trial_worked = works;
}

static bool was_tried(void) {
    return trial_answered;
}

static bool works_as_server(const char *script) {
    const Language *language = language_for("a.plain");
    ServerSource source;
    CHECK(language_server_source(language, &source));
    char command[1000];
    snprintf(command, sizeof command,
             "cd \"$HOME/Library/Application Support/Swan/Servers/plain-1\"; printf '%%s\\n' '#!/bin/sh' '%s' > plain", script);
    shell(command);
    trial_answered = false;
    try_server(language, "1", tried);
    CHECK(wait_for(was_tried, 20));

    return trial_worked;
}

#define SAY(length, text) "printf \"Content-Length: " length "\\r\\n\\r\\n%s\" \"" text "\"; sleep 5"

static void check_trials(void) {
    CHECK(works_as_server(SAY("37", "{\\\"id\\\":1,\\\"result\\\":{\\\"capabilities\\\":{}}}")));
    CHECK(!works_as_server(SAY("35", "{\\\"id\\\":1,\\\"error\\\":{\\\"code\\\":-32600}}")));
    CHECK(!works_as_server("exit 1"));
    CHECK(!works_as_server("printf \"nonsense\\r\\n\\r\\n\"; sleep 5"));
}

static int found_count;

static void found(void) {
    found_count++;
}

static bool has_found(void) {
    return found_count > 0;
}

// What macOS gives to apps.
#define SYSTEM_PATH "/usr/bin:/bin:/usr/sbin:/sbin"

static void check_path(const char *folder, const char *path, const char *script, const char *expected) {
    char shell_path[PATH_MAX];
    snprintf(shell_path, sizeof shell_path, "%s/shell", folder);
    unlink(shell_path);

    if (script) {
        FILE *file = fopen(shell_path, "w");
        CHECK(file && fputs(script, file) >= 0 && fclose(file) == 0 && chmod(shell_path, 0755) == 0);
    }

    char *before = strdup(getenv("PATH"));
    CHECK(setenv("SHELL", shell_path, 1) == 0 && setenv("PATH", path, 1) == 0);
    found_count = 0;
    platform_find_programs(found);
    CHECK(wait_for(has_found, 20) && found_count == 1);
    CHECK(strcmp(getenv("PATH"), expected) == 0 && setenv("PATH", before, 1) == 0);
    free(before);
}

static void test_path(const char *folder) {
    check_path(folder, SYSTEM_PATH, "#!/bin/sh\necho hello\necho PATH=no\n[ \"$1\" = -ilc ] && PATH=/mine:/bin \"$2\"\n",
               "/mine:/bin");
    // A terminal has given the right one already.
    check_path(folder, "/other:/bin", "#!/bin/sh\necho PATH=/mine\n", "/other:/bin");
    check_path(folder, SYSTEM_PATH, "#!/bin/sh\nexit 1\n", SYSTEM_PATH);
    check_path(folder, SYSTEM_PATH, NULL, SYSTEM_PATH);
    // One that waits for an answer doesn't hold up the servers for ever.
    check_path(folder, SYSTEM_PATH, "#!/bin/sh\nexec sleep 100\n", SYSTEM_PATH);
}

static Release release_in(DownloadKind kind, const char *file, const char *text) {
    ServerSource source = {.name = "a", .kind = kind, .place = "b", .file = file, .program = "c"};

    return read_release(&source, text, strlen(text));
}

#define SUM "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"

// What each site answers, cut down to what matters.
static void test_releases(void) {
    static const char github[] =
        "{\"tag_name\":\"v2.0\",\"assets\":[{\"name\":\"other.zip\",\"browser_download_url\":\"https://x/other.zip\"},"
        "{\"name\":\"a-2.0.zip\",\"browser_download_url\":\"https://x/a-2.0.zip\",\"digest\":\"sha256:" SUM "\"}]}";
    Release release = release_in(DOWNLOAD_GITHUB, "a-{version}.zip", github);
    CHECK(strcmp(release.version, "2.0") == 0 && strcmp(release.url, "https://x/a-2.0.zip") == 0);
    CHECK(strcmp(release.checksum, SUM) == 0);
    free_release(&release);
    release = release_in(DOWNLOAD_GITHUB, "b.zip", github);
    CHECK(release.version && !release.url && !release.checksum);
    free_release(&release);

    // 64 bytes: a zero, and then all bits set.
    release = release_in(DOWNLOAD_NPM, NULL,
                         "{\"version\":\"7.1.2\",\"dist\":{\"tarball\":\"https://x/a.tgz\",\"integrity\":\"sha512-AP//////////////"
                         "//////////////////////////////////////////////////////////////////////w==\"}}");
    CHECK(strcmp(release.version, "7.1.2") == 0 && strcmp(release.url, "https://x/a.tgz") == 0);
    CHECK(strlen(release.checksum) == 128 && strncmp(release.checksum, "00ff", 4) == 0);
    CHECK(strspn(release.checksum + 2, "f") == 126);
    free_release(&release);

    release = release_in(DOWNLOAD_EXTENSION, NULL,
                         "{\"version\":\"1.2\",\"files\":{\"download\":\"https://x/a.vsix\",\"sha256\":\"https://x/a.sha256\"}}");
    CHECK(strcmp(release.url, "https://x/a.vsix") == 0 && strcmp(release.checksum, "https://x/a.sha256") == 0);
    free_release(&release);

    release = release_in(DOWNLOAD_NODE, NULL,
                         "[{\"version\":\"v27.1.0\",\"lts\":false},{\"version\":\"v26.2.0\",\"lts\":\"Name\"},"
                         "{\"version\":\"v24.0.0\",\"lts\":\"Old\"}]");
    CHECK(strcmp(release.version, "26.2.0") == 0 && strstr(release.url, "/v26.2.0/node-v26.2.0-darwin-"));
    free_release(&release);

    release = release_in(DOWNLOAD_GO, NULL, "{\"Version\":\"v0.21.1\",\"Time\":\"2026-01-01T00:00:00Z\"}");
    CHECK(strcmp(release.version, "0.21.1") == 0 && strcmp(release.url, "b") == 0 && !release.checksum);
    free_release(&release);
    release = release_in(DOWNLOAD_GO, NULL, "{\"Version\":\"v../x\"}");
    CHECK(!release.version);
    free_release(&release);

    // A version becomes part of a path, and a link has to be a safe one.
    release = release_in(DOWNLOAD_NPM, NULL,
                         "{\"version\":\"../../x\",\"dist\":{\"tarball\":\"http://x/a.tgz\",\"integrity\":\"sha512-AAAA\"}}");
    CHECK(!release.version && !release.url && !release.checksum);
    static const char *const nonsense[] = {"", "[]", "null", "{", "{\"version\":7,\"dist\":[],\"files\":1,\"assets\":{}}"};

    for (size_t i = 0; i < sizeof nonsense / sizeof *nonsense; i++) {
        for (int kind = DOWNLOAD_FIXED; kind <= DOWNLOAD_NODE; kind++) {
            release = release_in((DownloadKind)kind, "a", nonsense[i]);
            CHECK(!release.version && !release.url && !release.checksum);
        }
    }

    char *checksum = checksum_in("123  a\n" SUM "  b\n", "b");
    CHECK(checksum && strcmp(checksum, SUM) == 0);
    free(checksum);
    CHECK((checksum = checksum_in(SUM, "a")));
    free(checksum);
    CHECK(!checksum_in(SUM "  b\n", "a") && !checksum_in("", "a"));
}

// Swan reads languages.toml once, so this needs a Swan of its own.
static void test_downloads(const char *folder) {
    char home[PATH_MAX];
    snprintf(home, sizeof home, "%s/downloads", folder);
    CHECK(mkdir(home, 0700) == 0);
    pid_t child = fork();
    CHECK(child >= 0);

    if (child == 0) {
        CHECK(setenv("HOME", home, 1) == 0);
        check_downloads();
        check_trials();
        _exit(0);
    }

    int result;
    CHECK(waitpid(child, &result, 0) == child && result == 0);
}

static void test_programs_found(void) {
    test_path(getenv("HOME"));
}

// Most of the time goes to waiting for programs, so each test has a process and a home folder of its own.
int main(int count, char **arguments) {
    static const struct {
        const char *name;
        void (*run)(void);
    } tests[] = {
        {"found", test_programs_found},     {"programs", test_programs},   {"clangd", test_clangd},
        {"project", test_clangd_project},   {"alone", test_clangd_alone},  {"objc", test_clangd_objc},
        {"headers", test_clangd_headers},   {"many", test_clangd_many},  {"refusals", test_refusals},
    };
    enum { TESTS = sizeof tests / sizeof *tests };
    CHECK(count > 1);
    test_releases();
    pid_t children[TESTS];

    for (int i = 0; i < TESTS; i++) {
        char home[PATH_MAX];
        snprintf(home, sizeof home, "%s/%s", arguments[1], tests[i].name);
        children[i] = fork();
        CHECK(children[i] >= 0);

        if (children[i] == 0) {
            CHECK(mkdir(home, 0700) == 0);
            use_languages(home);
            tests[i].run();
            _exit(0);
        }
    }

    test_downloads(arguments[1]);
    bool passed = true;

    for (int i = 0; i < TESTS; i++) {
        int result;
        CHECK(waitpid(children[i], &result, 0) == children[i]);

        if (result != 0) {
            fprintf(stderr, "%s failed\n", tests[i].name);
            passed = false;
        }
    }

    CHECK(passed);
    printf("programs: passed\n");
}
