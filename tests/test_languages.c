#include "examples.h"

#include "language/syntax/install.h"
#include "language/syntax/languages.h"
#include "language/syntax/syntax.h"

#include <copyfile.h>
#include <dlfcn.h>
#include <stdarg.h>
#include <sys/wait.h>

static char home[PATH_MAX];
static int installed_count;

void platform_redraw(void) {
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

__attribute__((format(printf, 1, 2))) static const char *in_home(const char *format, ...) {
    static char paths[4][PATH_MAX];
    static int next;
    char *path = paths[next++ % 4];
    int length = snprintf(path, PATH_MAX, "%s/", home);
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(path + length, PATH_MAX - (size_t)length, format, arguments);
    va_end(arguments);

    return path;
}

static void write_text(const char *path, const char *text) {
    char folder[PATH_MAX];
    snprintf(folder, sizeof folder, "%.*s", (int)(strrchr(path, '/') - path), path);
    CHECK(platform_make_folder(folder));
    FILE *file = fopen(path, "w");
    CHECK(file && fputs(text, file) >= 0 && fclose(file) == 0);
}

static void configure(const char *text) {
    write_text(in_home(".swan/languages.toml"), text);
}

#define INSTALLED(name) in_home("Library/Application Support/Swan/Languages/%s-1", name)
#define ENTRY(name) "[language." name "]\nfiles = [\"*.test\"]\ngrammar = { git = \"nowhere\", rev = \"1\" }\n"

// Everything is right, so each test can break one thing. Its files end with .test.
static void add(const char *name) {
    glob_t parsers;
    CHECK(glob("build/languages/c-*/parser.so", 0, NULL, &parsers) == 0);
    char folder[PATH_MAX];
    char parser[PATH_MAX];
    char rules[PATH_MAX];
    snprintf(folder, sizeof folder, "%s", INSTALLED(name));
    snprintf(parser, sizeof parser, "%s/parser.so", folder);
    snprintf(rules, sizeof rules, "%s/highlights.scm", folder);
    CHECK(platform_make_folder(folder));
    CHECK(copyfile(parsers.gl_pathv[0], parser, NULL, COPYFILE_ALL) == 0);
    CHECK(copyfile("resources/languages/queries/c/highlights.scm", rules, NULL, COPYFILE_ALL) == 0);
    globfree(&parsers);
}

static Kind first_kind(const char *path) {
    Buffer *text = buffer_new(memcpy(malloc(9), "return 1;", 9), 9);
    Syntax *syntax = syntax_open(path, text);
    Kind kind = syntax_kind_at(syntax, 0);
    CHECK(syntax || syntax_may_pair(syntax, 0, '('));
    syntax_close(syntax);
    buffer_free(text);

    return kind;
}

static void check_plain(void) {
    CHECK(first_kind("a.test") == KIND_TEXT && first_kind("a.test") == KIND_TEXT);
}

static void count_installed(void) {
    installed_count++;
}

static void ignore(size_t current, size_t count) {
}

static void test_no_home(void) {
    CHECK(unsetenv("HOME") == 0);
    install_languages(count_installed, ignore);
    check_plain();
}

static void test_no_file(void) {
    install_languages(count_installed, ignore);
    check_plain();
}

static void test_wrong_file(void) {
    configure("[language.c\n");
    install_languages(count_installed, ignore);
    check_plain();
}

static void test_wrong_values(void) {
    add("c");
    configure("language.a = 1\nlanguage.b = { files = [\"*.test\"] }\n"
              "language.d = { files = [\"*.test\"], grammar = { git = 5 } }\n"
              "language.e = { files = \"*.test\", grammar = { git = \"nowhere\", rev = \"1\" } }\n"
              "[language.c]\nfiles = [1, \"\", \"*.test\"]\nunpaired = 7\nline_comments = [2]\nempty_strings = [\"\"]\n"
              "grammar = { git = \"nowhere\", rev = \"1\" }\n");
    CHECK(first_kind("a.test") == KIND_KEYWORD);
}

static void test_works(void) {
    add("c");
    configure(ENTRY("c"));
    const char *parser = in_home("Library/Application Support/Swan/Languages/c-1/parser.so");
    install_languages(count_installed, ignore);
    CHECK(installed_count == 0);
    CHECK(first_kind("a.txt") == KIND_TEXT && !dlopen(parser, RTLD_NOLOAD));
    CHECK(first_kind("/b/a.test") == KIND_KEYWORD && dlopen(parser, RTLD_NOLOAD));
}

static bool may_pair(const char *code, char open) {
    size_t length = strlen(code);
    Buffer *text = buffer_new(memcpy(malloc(length), code, length), length);
    Syntax *syntax = syntax_open("a.test", text);
    bool may = syntax_may_pair(syntax, length, open);
    syntax_close(syntax);
    buffer_free(text);

    return may;
}

// C needs neither setting, but other languages do.
static void test_pair_settings(void) {
    add("c");
    configure("[language.c]\nfiles = [\"*.test\"]\nunpaired = [\"'\"]\ncode_in_strings = [\"${\"]\n"
              "line_comments = [\"//\"]\ngrammar = { git = \"nowhere\", rev = \"1\" }\n");
    CHECK(may_pair("int a = ", '(') && !may_pair("int a = ", '\''));
    CHECK(may_pair("// $", '{') && !may_pair("// $", '(') && !may_pair("// a", '{'));
}

static void test_file_names(void) {
    add("c");
    configure("[language.c]\nfiles = [\"Makefile\", \"*.one\", \"*.two\"]\n"
              "grammar = { git = \"nowhere\", rev = \"1\" }\n");
    CHECK(first_kind("/b/Makefile") == KIND_KEYWORD && first_kind("a.one") == KIND_KEYWORD);
    CHECK(first_kind("a.two") == KIND_KEYWORD && first_kind("one") == KIND_TEXT && first_kind(".one") == KIND_TEXT);
    CHECK(first_kind("/b/aMakefile") == KIND_TEXT && first_kind("Makefile/a") == KIND_TEXT);
}

static void test_damaged_parser(void) {
    add("c");
    configure(ENTRY("c"));
    write_text(in_home("Library/Application Support/Swan/Languages/c-1/parser.so"), "not a library");
    check_plain();
}

static void test_no_function(void) {
    add("other");
    configure(ENTRY("other"));
    check_plain();
}

static void test_no_rules(void) {
    add("c");
    configure(ENTRY("c"));
    CHECK(unlink(in_home("Library/Application Support/Swan/Languages/c-1/highlights.scm")) == 0);
    check_plain();
}

static void test_wrong_rules(void) {
    add("c");
    configure(ENTRY("c"));
    write_text(in_home(".swan/queries/c/highlights.scm"), "(comment) @comment\n(no_such_node) @string\n");
    check_plain();
}

static void test_unfinished_rules(void) {
    add("c");
    configure(ENTRY("c"));
    write_text(in_home(".swan/queries/c/highlights.scm"), "(comment");
    check_plain();
}

static void test_own_rules(void) {
    add("c");
    configure(ENTRY("c"));
    write_text(in_home(".swan/queries/c/highlights.scm"), "\"return\" @string\n");
    CHECK(first_kind("a.test") == KIND_STRING);
}

static void check_rules(const char *rules, Kind expected) {
    static int number;
    pid_t child = fork();
    number++;

    if (child == 0) {
        char folder[PATH_MAX];
        snprintf(folder, sizeof folder, "%s/%d", home, number);
        snprintf(home, sizeof home, "%s", folder);
        CHECK(setenv("HOME", home, 1) == 0);
        add("c");
        configure(ENTRY("c"));
        write_text(in_home(".swan/queries/c/highlights.scm"), rules);
        CHECK(first_kind("a.test") == expected);
        _exit(0);
    }

    int result;
    CHECK(waitpid(child, &result, 0) == child && result == 0);
}

// Grammars have more names than Swan has kinds, and conditions that Swan may not have.
static void test_rules_of_others(void) {
    check_rules("\"return\" @keyword.control.return @spell\n", KIND_KEYWORD);
    check_rules("\"return\" @constructor\n", KIND_TYPE);
    check_rules("\"return\" @string\n\"return\" @variable.builtin\n", KIND_TEXT);
    check_rules("\"return\" @string\n\"return\" @remark\n", KIND_STRING);
    check_rules("\"return\" @string\n\"return\" @key\n\"return\" @keywords\n", KIND_STRING);
    check_rules("(\"return\" @string (#eq? @string \"x\"))\n", KIND_TEXT);
    check_rules("(\"return\" @string (#set! \"priority\" 90) (#not-eq? @string \"x\"))\n", KIND_STRING);
    check_rules("(\"return\" @string (#eq? @string \"return\"))\n", KIND_STRING);
    check_rules("(\"return\" @string (#not-eq? @string \"return\"))\n", KIND_TEXT);
    check_rules("(\"return\" @string (#any-of? @string \"x\" \"return\"))\n", KIND_STRING);
    check_rules("(\"return\" @string (#any-of? @string \"x\" \"returns\"))\n", KIND_TEXT);
    check_rules("(\"return\" @string (#not-any-of? @string \"x\" \"return\"))\n", KIND_TEXT);
    // Every condition has to hold, and one that Swan doesn't have means that the rule isn't used.
    check_rules("(\"return\" @string (#eq? @string \"return\") (#eq? @string \"x\"))\n", KIND_TEXT);
    check_rules("(\"return\" @string (#eq? @string \"return\") (#match? @string \"^r\"))\n", KIND_TEXT);
    check_rules("(\"return\" @string (#eq? @string @string))\n", KIND_TEXT);
    check_rules("(\"return\" @string (#set! \"priority\" 90))\n", KIND_STRING);
}

static void test_rules_of_grammars(void) {
    link_folder("build/languages", home, "Library/Application Support/Swan/Languages");
    size_t length;
    // As entries of your own, they don't get Swan's rules.
    char *text = read_file("resources/languages/languages.toml", &length);
    configure(text);
    free(text);
    char *code = read_file("tests/languages/c/sample.c", &length);
    Buffer *buffer = buffer_new(code, length);
    Syntax *syntax = syntax_open("sample.c", buffer);
    size_t kinds[KIND_COUNT] = {0};

    for (size_t i = 0; i < length; i++) {
        kinds[syntax_kind_at(syntax, i)]++;
    }

    CHECK(kinds[KIND_KEYWORD] > 0 && kinds[KIND_TYPE] + kinds[KIND_FUNCTION] > 0);
    syntax_close(syntax);
    buffer_free(buffer);
}

// Naming one is enough, and an entry of your own takes its place.
static void test_listed(void) {
    link_folder("build/languages", home, "Library/Application Support/Swan/Languages");
    configure("languages = [\"json\", \"c\", \"c\"]\n[language.json]\nfiles = [\"*.own\"]\n"
              "grammar = { git = \"nowhere\", rev = \"1\" }\n[server.clangd]\nrun = [\"my-clangd\", \"--fast\"]\n");
    size_t count;
    languages_all(&count);
    CHECK(count == 2 && first_kind("a.c") == KIND_KEYWORD);
    CHECK(language_for("a.own") && !language_for("a.json") && !language_for("a.svelte"));
    const Language *c = language_for("a.c");
    // Without Objective-C in the list, no header is in it.
    CHECK(language_for("a.h") == c);
    CHECK(strcmp(language_server(c), "clangd") == 0 && strcmp(language_server_program(c), "my-clangd") == 0);
    CHECK(strcmp(language_server_argument(c, 0), "--fast") == 0 && !language_server_argument(c, 1));
}

// Markdown can't be read without the one for its lines, which no file is.
static void test_needed(void) {
    link_folder("build/languages", home, "Library/Application Support/Swan/Languages");
    configure("languages = [\"markdown\"]\n");
    size_t count;
    const Language *all = languages_all(&count);
    CHECK(count == 2 && language_called("markdown_inline") && !language_called("c"));
    CHECK(strcmp(all[0].name, "markdown") == 0 && strcmp(language_for("a.md")->name, "markdown") == 0);
}

static void test_unknown_language(void) {
    configure("languages = [\"klingon\"]\n");
    check_plain();
}

static void test_broken_beside_working(void) {
    add("c");
    add("other");
    configure("[language.other]\nfiles = [\"*.broken\"]\ngrammar = { git = \"nowhere\", rev = \"1\" }\n"
              "[language.c]\nfiles = [\"*.test\"]\ngrammar = { git = \"nowhere\", rev = \"1\" }\n");
    CHECK(first_kind("a.broken") == KIND_TEXT && first_kind("a.test") == KIND_KEYWORD);
}

static void git(const char *folder, const char *const *arguments) {
    const char *all[20] = {"git", "-C", folder, "-c", "user.name=test", "-c", "user.email=test@example.com",
                           "-c", "commit.gpgsign=false"};

    for (int i = 9; *arguments; i++) {
        all[i] = *arguments++;
    }

    CHECK(platform_run(all));
}

#define GIT(...) git(in_home("source"), (const char *const[]){__VA_ARGS__, NULL})

static void make_grammar(const char *folder, const char *parser) {
    write_text(in_home("source/%s/src/parser.c", folder), parser);
    write_text(in_home("source/queries/highlights.scm"), "(comment) @comment\n");
    GIT("init", "--quiet");
    GIT("add", ".");
    GIT("commit", "--quiet", "--message=test");
    GIT("update-ref", "refs/tags/1", "HEAD");
    char text[PATH_MAX * 2];
    snprintf(text, sizeof text,
             "[language.future]\nfiles = [\"*.test\"]\ngrammar = { git = \"%s\", rev = \"1\", path = \"%s\" }\n"
             "[language.future_head]\ngrammar = { git = \"%s\", path = \"%s\" }\n",
             in_home("source"), folder, in_home("source"), folder);
    configure(text);
}

// What a grammar for a Tree-sitter far in the future would look like. The version comes first.
#define FUTURE "const void *tree_sitter_future(void) { static const unsigned grammar[256] = {99}; return grammar; }\n"

static bool exists(const char *path) {
    return access(path, F_OK) == 0;
}

static void test_install(void) {
    make_grammar("sub/folder", "#include \"part.h\"\n");
    write_text(in_home("source/sub/folder/src/part.h"), "");
    write_text(in_home("source/sub/folder/src/scanner.c"), FUTURE);
    GIT("add", ".");
    GIT("commit", "--quiet", "--message=scanner");
    GIT("update-ref", "refs/tags/1", "HEAD");

    // Swan can be the editor that git opens, and must leave that project alone.
    CHECK(setenv("GIT_DIR", in_home("other"), 1) == 0);
    install_languages(count_installed, ignore);
    CHECK(installed_count == 2 && !exists(in_home("other")));
    CHECK(exists(in_home("Library/Application Support/Swan/Languages/future-1/highlights.scm")));
    CHECK(exists(in_home("Library/Application Support/Swan/Languages/future_head-HEAD/parser.so")));

    // They stay installed, so nothing happens the next time.
    install_languages(count_installed, ignore);
    CHECK(installed_count == 2);
    check_plain();
}

static void test_empty_grammar(void) {
    make_grammar(".", "const void *tree_sitter_future(void) { return 0; }\n");
    install_languages(count_installed, ignore);
    check_plain();
}

static void test_not_found(void) {
    configure(ENTRY("nothing"));
    install_languages(count_installed, ignore);
    CHECK(installed_count == 0 && !exists(INSTALLED("nothing")));
    check_plain();
}

static void test_does_not_compile(void) {
    make_grammar(".", "this isn't C\n");
    char text[PATH_MAX * 2];
    snprintf(text, sizeof text, "[language.c]\nfiles = [\"*.test\"]\ngrammar = { git = \"%s\", rev = \"1\" }\n",
             in_home("source"));
    configure(text);
    install_languages(count_installed, ignore);
    CHECK(installed_count == 0 && !exists(in_home("Library/Application Support/Swan/Languages/c-1/parser.so")));
    check_plain();
}

static void test_rules_not_copied(void) {
    make_grammar(".", FUTURE);
    char text[PATH_MAX * 2];
    snprintf(text, sizeof text, "[language.future]\ngrammar = { git = \"%s\", rev = \"1\" }\n", in_home("source"));
    configure(text);
    const char *rules = in_home("Library/Application Support/Swan/Languages/future-1/highlights.scm");
    CHECK(platform_make_folder(rules));
    install_languages(count_installed, ignore);
    CHECK(installed_count == 0 && !exists(in_home("Library/Application Support/Swan/Languages/future-1/parser.so")));

    // Nothing is in the way the next time.
    CHECK(rmdir(rules) == 0);
    install_languages(count_installed, ignore);
    CHECK(installed_count == 1 && exists(rules));
}

static void test_no_git(void) {
    configure(ENTRY("c"));
    CHECK(setenv("PATH", home, 1) == 0);
    install_languages(count_installed, ignore);
    check_plain();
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
    const char *first = strstr(report, "swan: ");
    bool once = first && !strstr(first + 1, "swan: ");

    // Git and the compiler may add their own explanation.
    if (!succeeded || (test.report ? !once || !strstr(first, test.report) : length > 0)) {
        fprintf(stderr, "test %d should report \"%s\", and not:\n%s\n", number, test.report ? test.report : "", report);
        abort();
    }

    free(report);
}

int main(int count, char **arguments) {
    static const Test tests[] = {
        {test_no_home, NULL},
        {test_no_file, NULL},
        {test_wrong_file, "languages.toml"},
        {test_wrong_values, NULL},
        {test_works, NULL},
        {test_file_names, NULL},
        {test_pair_settings, NULL},
        {test_damaged_parser, "dlopen"},
        {test_no_function, "tree_sitter_other"},
        {test_no_rules, "no highlights.scm"},
        {test_wrong_rules, "mistake on line 2"},
        {test_unfinished_rules, "mistake on line 1"},
        {test_own_rules, NULL},
        {test_rules_of_others, NULL},
        {test_rules_of_grammars, NULL},
        {test_listed, NULL},
        {test_needed, NULL},
        {test_unknown_language, "doesn't know the language “klingon”"},
        {test_broken_beside_working, "tree_sitter_other"},
        {test_install, "another version of Tree-sitter"},
        {test_empty_grammar, "grammar is empty"},
        {test_not_found, "Couldn't install"},
        {test_does_not_compile, "Couldn't install"},
        {test_rules_not_copied, "Couldn't install"},
        {test_no_git, "Couldn't install"},
    };
    CHECK(count > 1);

    for (int i = 0; i < (int)(sizeof tests / sizeof *tests); i++) {
        run(arguments[1], i, tests[i]);
    }

    printf("languages: passed\n");
}
