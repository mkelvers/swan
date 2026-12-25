#include "examples.h"

#include "platform.h"
#include "syntax/syntax.h"

#include <copyfile.h>
#include <dlfcn.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static char home[PATH_MAX];

void platform_redraw(void) {
}

void platform_background(void (*work)(void *), void (*done)(void *), void *context) {
    work(context);
    done(context);
}

static const char *place(const char *language, const char *file) {
    static char paths[4][PATH_MAX];
    static int next;
    char *path = paths[next++ % 4];
    snprintf(path, PATH_MAX, "%s/.swan/languages/%s/%s", home, language, file);

    return path;
}

static void write_text(const char *path, const char *text) {
    FILE *file = fopen(path, "w");
    CHECK(file && fputs(text, file) >= 0 && fclose(file) == 0);
}

static void copy(const char *from, const char *to) {
    CHECK(copyfile(from, to, NULL, COPYFILE_ALL) == 0);
}

// Everything is right, so each test can break one thing. Its files end with .test.
static void add(const char *name, const char *parser) {
    char folder[PATH_MAX];
    snprintf(folder, sizeof folder, "%s/.swan", home);
    mkdir(folder, 0700);
    snprintf(folder, sizeof folder, "%s/.swan/languages", home);
    mkdir(folder, 0700);
    CHECK(mkdir(place(name, ""), 0700) == 0);
    copy(parser, place(name, "parser.dylib"));
    copy("languages/c/highlights.scm", place(name, "highlights.scm"));
    write_text(place(name, "settings"), "files *.test\n");
}

#define C_PARSER "build/languages/c/parser.dylib"

static Kind first_kind(const char *path) {
    Buffer *text = buffer_new(memcpy(malloc(9), "return 1;", 9), 9);
    Syntax *syntax = syntax_open(path, text);
    Kind kind = syntax_kind_at(syntax, 0);
    CHECK(!syntax == !kind && (syntax || syntax_may_pair(syntax, 0, '(')));
    syntax_close(syntax);
    buffer_free(text);

    return kind;
}

static void check_plain(void) {
    CHECK(first_kind("a.test") == KIND_TEXT && first_kind("a.test") == KIND_TEXT);
}

static void test_no_home(void) {
    CHECK(unsetenv("HOME") == 0);
    check_plain();
}

static void test_no_languages(void) {
    check_plain();
}

static void test_works(void) {
    add("c", C_PARSER);
    CHECK(first_kind("a.txt") == KIND_TEXT && !dlopen(place("c", "parser.dylib"), RTLD_NOLOAD));
    CHECK(first_kind("/b/a.test") == KIND_KEYWORD && dlopen(place("c", "parser.dylib"), RTLD_NOLOAD));
}

static void test_settings(void) {
    add("c", C_PARSER);
    write_text(place("c", "settings"), "\r\nfilesystem x\r\nlater something\r\n\r\nfiles Makefile\r\nfiles *.one\r\nfiles *.two");
    CHECK(first_kind("/b/Makefile") == KIND_KEYWORD && first_kind("a.one") == KIND_KEYWORD);
    CHECK(first_kind("a.two") == KIND_KEYWORD && first_kind("one") == KIND_TEXT);
    CHECK(first_kind("/b/aMakefile") == KIND_TEXT && first_kind("Makefile/a") == KIND_TEXT);
    CHECK(first_kind("x") == KIND_TEXT);
}

static void test_empty_settings(void) {
    add("c", C_PARSER);
    write_text(place("c", "settings"), "");
    check_plain();
}

static void test_no_settings(void) {
    add("c", C_PARSER);
    CHECK(unlink(place("c", "settings")) == 0);
    check_plain();
}

static void test_no_parser(void) {
    add("c", C_PARSER);
    CHECK(unlink(place("c", "parser.dylib")) == 0);
    check_plain();
}

static void test_damaged_parser(void) {
    add("c", C_PARSER);
    write_text(place("c", "parser.dylib"), "not a library");
    check_plain();
}

static void test_no_function(void) {
    add("other", C_PARSER);
    check_plain();
}

static void test_wrong_version(void) {
    add("wrong_version", "build/wrong_version.dylib");
    check_plain();
}

static void test_empty_grammar(void) {
    add("empty", "build/wrong_version.dylib");
    check_plain();
}

static void test_no_rules(void) {
    add("c", C_PARSER);
    CHECK(unlink(place("c", "highlights.scm")) == 0);
    check_plain();
}

static void test_wrong_rules(void) {
    add("c", C_PARSER);
    write_text(place("c", "highlights.scm"), "(comment) @comment\n(no_such_node) @string\n");
    check_plain();
}

static void test_unfinished_rules(void) {
    add("c", C_PARSER);
    write_text(place("c", "highlights.scm"), "(comment");
    check_plain();
}

static void test_unknown_kind(void) {
    add("c", C_PARSER);
    write_text(place("c", "highlights.scm"), "\"return\" @keyword\n(comment) @remark\n");
    check_plain();
}

static void test_broken_beside_working(void) {
    add("a", C_PARSER);
    write_text(place("a", "settings"), "files *.broken\n");
    add("c", C_PARSER);
    CHECK(first_kind("a.broken") == KIND_TEXT && first_kind("a.test") == KIND_KEYWORD);
}

typedef struct {
    void (*run)(void);
    const char *report;
} Test;

// Swan looks for languages once, so every test needs a Swan and a home of its own.
static void run(const char *folder, int number, Test test) {
    snprintf(home, sizeof home, "%s/%d", folder, number);
    CHECK(mkdir(home, 0700) == 0 && setenv("HOME", home, 1) == 0);
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/report", home);
    pid_t child = fork();
    CHECK(child >= 0);

    if (child == 0) {
        CHECK(freopen(path, "w", stderr));
        test.run();
        fflush(stderr);
        _exit(0);
    }

    int result;
    size_t length;
    CHECK(waitpid(child, &result, 0) == child);
    char *report = read_file(path, &length);
    bool succeeded = WIFEXITED(result) && WEXITSTATUS(result) == 0;

    // A broken language says so once, and only once.
    bool once = strchr(report, '\n') == report + length - 1;

    if (!succeeded || (test.report ? !once || !strstr(report, test.report) : length > 0)) {
        fprintf(stderr, "test %d should report \"%s\", and not:\n%s\n", number, test.report ? test.report : "", report);
        abort();
    }

    free(report);
}

int main(int count, char **arguments) {
    static const Test tests[] = {
        {test_no_home, NULL},
        {test_no_languages, NULL},
        {test_works, NULL},
        {test_settings, NULL},
        {test_empty_settings, NULL},
        {test_no_settings, NULL},
        {test_no_parser, "dlopen"},
        {test_damaged_parser, "dlopen"},
        {test_no_function, "tree_sitter_other"},
        {test_wrong_version, "another version of Tree-sitter"},
        {test_empty_grammar, "grammar is empty"},
        {test_no_rules, "highlights.scm: The file or its folder no longer exists."},
        {test_wrong_rules, "mistake on line 2"},
        {test_unfinished_rules, "mistake on line 1"},
        {test_unknown_kind, "@remark"},
        {test_broken_beside_working, "tree_sitter_a"},
    };
    CHECK(count > 1);

    for (int i = 0; i < (int)(sizeof tests / sizeof *tests); i++) {
        run(arguments[1], i, tests[i]);
    }

    printf("languages: passed\n");
}
