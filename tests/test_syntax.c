#include "examples.h"

#include "language/syntax/syntax.c"
#include "language/syntax/frameworks.h"
#include "language/syntax/headers.h"

#include <pthread.h>

typedef struct Work {
    struct Work *next;
    void (*work)(void *);
    void (*done)(void *);
    void *context;
} Work;

static bool threaded;
static Work *waiting;
static Work *finished;
static int running;
static int background_count;
static int valid_count;
static int redraws;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static pthread_t main_thread;
static double now;
static double seconds_per_look;

double platform_time(void) {
    if (!pthread_equal(pthread_self(), main_thread)) {
        return 0;
    }

    return now += seconds_per_look;
}

// What a few frameworks have in their headers.
static const char *const sdk[][2] = {
    {"/mac/Foundation.framework/Headers/Foundation.h", "#import <Foundation/NSObjCRuntime.h>\n"},
    {"/mac/Foundation.framework/Headers/NSObjCRuntime.h", "#define NAME @\"\"\n@class NSString;\n"},
    {"/mac/Macros.framework/Headers/Macros.h",
     "#include <Foundation/Foundation.h>\nNS_ASSUME_NONNULL_BEGIN\nvoid one(void);\nNS_ASSUME_NONNULL_END\n"},
    {"/mac/Umbrella.framework/Headers/Umbrella.h", "#import <Inner/Inner.h>\n"},
    {"/mac/Umbrella.framework/Frameworks/Inner.framework/Headers/Inner.h", "#import <Beside/Beside.h>\n"},
    {"/mac/Umbrella.framework/Frameworks/Beside.framework/Headers/Beside.h", "#import \"Own.h\"\n"},
    {"/mac/Umbrella.framework/Frameworks/Beside.framework/Headers/Own.h", "@protocol Own;\n"},
    {"/phone/PhoneKit.framework/Headers/PhoneKit.h", "@class Phone;\n"},
    {"/mac/Plain.framework/Headers/Plain.h", "#include <Plain/Circle.h>\n#include <stdio.h>\n#include \"gone.h\"\n"},
    {"/mac/Plain.framework/Headers/Circle.h", "/* @class A; */\n#import <Plain/Plain.h>\n#define A @\"\" \\\n @class\n"},
    {"/mac/Plain.framework/Headers/Part.h", "@class Part;\n"},
    {"/mac/Both.framework/Headers/Both.h",
     "#ifdef __OBJC__\n#if ONE\n#import <Foundation/Foundation.h>\n#else\n@class A;\n#endif\n@class B;\n#else // C\n"
     "typedef void *B;\n#endif\n"},
    {"/mac/Guards.framework/Headers/Guards.h",
     "#if defined(__OBJC__) && ONE\n@class A;\n#endif\n#ifndef __OBJC__\nint a;\n#else\n@class A;\n#endif\n"
     "#if !__OBJC2__ // or 2 || 3\nint a;\n#elif ONE\n@class A;\n#else\n@class A;\n#endif\n# if (__OBJC__)\n@class A;\n"
     "#endif\n#if TWO || __SOME_OBJC__\nint b;\n#elif __has_include(<a/b.h>) && __OBJC2__\n@class A;\n#endif\n"
     "#if 0\n@class A;\n#endif\n"},
    {"/mac/Else.framework/Headers/Else.h", "#if __OBJC__\nint a;\n#else\n@class A;\n#endif\n"},
    {"/mac/Ended.framework/Headers/Ended.h", "#if __OBJC__\nint a;\n#endif\n@class A;\n"},
    {"/mac/Grouped.framework/Headers/Grouped.h",
     "#if __OBJC__ && (ONE || TWO)\n@class A;\n#endif\n#if !(ONE || !defined(__OBJC__))\n@class A;\n#endif\n"
     "#if ((__OBJC__) && ONE(1, (2))) || (0)\n@class A;\n#endif\n#if 1\nint a;\n#else\n@class A;\n#endif\n"},
    {"/mac/Compared.framework/Headers/Compared.h", "#if __OBJC__ == 0\n@class A;\n#endif\n"},
    {"/mac/Either.framework/Headers/Either.h", "#if __OBJC__ && ONE || (TWO)\n@class A;\n#endif\n"},
    {"/mac/Commented.framework/Headers/Commented.h", "#if __OBJC__ /* or */ || 1 // both\n@class A;\n#endif\n"},
    {"/mac/Quoted.framework/Headers/Quoted.h", "#define ALL \"/*\"\n@class A;\n"},
    {"/mac/Letters.framework/Headers/Letters.h", "#define QUOTE '\"' /* or\nmore\n@class A; */\n"},
    {"/mac/Unclosed.framework/Headers/Unclosed.h", "#error Don't\n@class A;\n"},
    {"/mac/Broken.framework/Headers/Broken.h",
     "#if \\\n__OBJC__\n@class A;\n#endif\n#\\\r\nifdef /* \n */ __OBJC__\r\n@class A;\r\n#endif\r\n"},
    {"/mac/Further.framework/Headers/Further.h", "#import \\\n<Foundation/Foundation.h>\n"},
};

static char *deep_header;

static const char *in_sdk(const char *path) {
    if (strcmp(path, "/mac/Deep.framework/Headers/Deep.h") == 0) {
        return deep_header;
    }

    for (size_t i = 0; i < sizeof sdk / sizeof *sdk; i++) {
        if (strcmp(sdk[i][0], path) == 0) {
            return sdk[i][1];
        }
    }

    return NULL;
}

bool platform_is_folder(const char *path) {
    if (strcmp(path, "/mac/Deep.framework/Headers") == 0) {
        return true;
    }

    for (size_t i = 0; i < sizeof sdk / sizeof *sdk; i++) {
        size_t length = strlen(path);

        if (strncmp(sdk[i][0], path, length) == 0 && sdk[i][0][length] == '/') {
            return true;
        }
    }

    return false;
}

int platform_frameworks(char *folders[FRAMEWORK_FOLDERS]) {
    folders[0] = strdup("/mac");
    folders[1] = strdup("/phone");

    return 2;
}

bool platform_read(const char *path, char **bytes, size_t *length, FileStamp *stamp, char error[ERROR_LIMIT]) {
    const char *header = in_sdk(path);
    *bytes = header ? strdup(header) : read_file(path, length);
    *length = header ? strlen(header) : *length;

    return true;
}

FileStamp platform_stamp(const char *path) {
    return (FileStamp){.file = in_sdk(path) || access(path, F_OK) == 0};
}

char *platform_resource(const char *name) {
    char path[64];
    snprintf(path, sizeof path, "build/%s", name);

    return strdup(path);
}

void platform_redraw(void) {
    redraws++;
}

static void *run_work(void *context) {
    Work *work = context;
    work->work(work->context);
    pthread_mutex_lock(&lock);
    work->next = finished;
    finished = work;
    running--;
    pthread_cond_signal(&changed);
    pthread_mutex_unlock(&lock);

    return NULL;
}

void platform_background(void (*work)(void *), void (*done)(void *), void *context) {
    Work *added = malloc(sizeof *added);
    *added = (Work){waiting, work, done, context};
    background_count++;

    if (!threaded) {
        waiting = added;
        return;
    }

    pthread_mutex_lock(&lock);
    running++;
    pthread_mutex_unlock(&lock);
    pthread_t thread;
    CHECK(pthread_create(&thread, NULL, run_work, added) == 0 && pthread_detach(thread) == 0);
}

static bool finish_one(void) {
    Work *work = waiting;

    if (threaded) {
        pthread_mutex_lock(&lock);
        work = finished;
        finished = work ? work->next : NULL;
        pthread_mutex_unlock(&lock);
    } else if (work) {
        waiting = work->next;
        double pace = seconds_per_look;
        seconds_per_look = 0;
        work->work(work->context);
        seconds_per_look = pace;
    }

    if (work) {
        work->done(work->context);
        free(work);
    }

    return work;
}

static void finish_work(void) {
    for (;;) {
        while (finish_one()) {
        }

        pthread_mutex_lock(&lock);
        bool idle = running == 0 && !finished;

        while (running > 0 && !finished) {
            pthread_cond_wait(&changed, &lock);
        }

        pthread_mutex_unlock(&lock);

        if (idle) {
            return;
        }
    }
}

static bool same_nodes(TSNode a, TSNode b) {
    uint32_t count = ts_node_child_count(a);
    TSPoint starts[] = {ts_node_start_point(a), ts_node_start_point(b)};
    TSPoint ends[] = {ts_node_end_point(a), ts_node_end_point(b)};
    bool same = ts_node_symbol(a) == ts_node_symbol(b) && ts_node_start_byte(a) == ts_node_start_byte(b) &&
                ts_node_end_byte(a) == ts_node_end_byte(b) && starts[0].row == starts[1].row &&
                starts[0].column == starts[1].column && ends[0].row == ends[1].row &&
                ends[0].column == ends[1].column && ts_node_is_missing(a) == ts_node_is_missing(b) &&
                ts_node_is_extra(a) == ts_node_is_extra(b) && count == ts_node_child_count(b);

    for (uint32_t i = 0; same && i < count; i++) {
        same = same_nodes(ts_node_child(a, i), ts_node_child(b, i));
    }

    return same;
}

static char *flatten(const Buffer *text) {
    char *bytes = malloc(buffer_length(text) + 1);
    CHECK(buffer_read(text, 0, buffer_length(text), bytes) == buffer_length(text));

    return bytes;
}

static void check_kinds(Syntax *syntax, const Buffer *text) {
    size_t length = buffer_length(text);
    unsigned char *expected = calloc(length + 1, 1);
    size_t count = length > 0 ? find_matches(syntax, 0, length) : 0;

    for (size_t i = 0; i < count; i++) {
        Match match = syntax->matches[i];
        memset(expected + match.start, match.kind, match.end - match.start);
    }

    for (size_t i = 0; i < length; i++) {
        CHECK(syntax_kind_at(syntax, i) == expected[i]);
    }

    CHECK(syntax_kind_at(syntax, length) == KIND_TEXT);
    free(expected);
}

static void check_tree(Syntax *syntax, const Buffer *text) {
    CHECK(!syntax->job && syntax->tree);
    char *bytes = flatten(text);
    TSParser *parser = ts_parser_new();
    CHECK(ts_parser_set_language(parser, ts_tree_language(syntax->tree)));
    TSTree *fresh = ts_parser_parse_string(parser, NULL, bytes, (uint32_t)buffer_length(text));
    TSNode root = ts_tree_root_node(syntax->tree);
    TSNode expected = ts_tree_root_node(fresh);
    CHECK(ts_node_end_byte(root) == buffer_length(text) && !ts_node_has_changes(root));
    CHECK(ts_node_has_error(root) == ts_node_has_error(expected));

    // Tree-sitter may explain broken code differently depending on the edits before it.
    if (!ts_node_has_error(expected)) {
        CHECK(same_nodes(root, expected));
        valid_count++;
    }

    check_kinds(syntax, text);

    ts_tree_delete(fresh);
    ts_parser_delete(parser);
    free(bytes);
}

static Buffer *load(const char *path) {
    size_t length;
    char *bytes = read_file(path, &length);
    CHECK(length < SYNTAX_LIMIT);

    return buffer_new(bytes, length);
}

static void replace_all(Buffer *text, const char *with, size_t length) {
    buffer_replace(text, 0, buffer_length(text), with, length);
}

static void test_languages(void) {
    CHECK(language_for("a.c") && language_for("/some/folder/a.b.h") == language_for("a.c"));
    CHECK(!language_for("a.txt") && !language_for("c") && !language_for("a.cc") && !language_for("a.c/b"));
    Buffer *text = buffer_new(NULL, 0);
    CHECK(!syntax_open(language_for("a.txt"), text) && !syntax_open(NULL, text) && syntax_may_pair(NULL, 0, '('));
    syntax_update(NULL, text);
    syntax_close(NULL);
    buffer_free(text);
}

static int reports;

static void heard_of_headers(void) {
    reports++;
}

// The first look only starts reading the framework, and later ones know.
static void test_frameworks_in_background(const Language *c, const Language *objc) {
    static const char text[] = "#import <Else/Else.h>\n#import <Plain/Plain.h>";
    Buffer *buffer = buffer_new(strdup(text), sizeof text - 1);
    int started = background_count;
    headers_report_to(heard_of_headers);
    CHECK(language_in("a.h", buffer, NULL).language == c && language_in("a.h", buffer, NULL).language == c);
    CHECK(background_count == started + 1 && reports == 0);

    while (reports == 0) {
        finish_one();
    }

    CHECK(language_in("a.h", buffer, NULL).language == objc && background_count == started + 1 && reports == 1);
    headers_report_to(NULL);
    buffer_free(buffer);
}

static void test_deep_conditions(void) {
    enum { DEPTH = 1000000 };
    Framework framework = framework_known("Deep/Deep.h", 11);
    CHECK(framework == FRAMEWORK_UNREAD);
    deep_header = malloc(DEPTH + 32);
    memcpy(deep_header, "#if ", 4);
    memset(deep_header + 4, '(', DEPTH / 2);
    memset(deep_header + 4 + DEPTH / 2, '!', DEPTH / 2);
    strcpy(deep_header + 4 + DEPTH, "\n#endif\n@class A;\n");
    framework_read("Deep/Deep.h");
    CHECK(framework_known("Deep/Deep.h", 11) == FRAMEWORK_OBJC);
    free(deep_header);
    deep_header = NULL;
}

static void test_headers(void) {
    test_deep_conditions();
    static const struct {
        const char *text;
        bool objc;
    } cases[] = {
        {"", false},
        {"int one(void);\n#include <stdio.h>\n#import <Plain/Plain.h>\n#import \"no-such.h\"", false},
        {"// @interface\n/* @end\n@class A; */\n#define A \"@\\\"@protocol\" '@' '\\'' \"@class\"", false},
        {"#ifdef __ASSEMBLER__\n.type one, @function\nbl two@PLT @ class\n#endif", false},
        {"#error Don't use @interface here\n/* #import <Foundation/Foundation.h> */", false},
        {"@interfaces @class_ @end_of @", false},
        {"#define CELL <Foundation/Foundation.h>\n#important <Foundation/Foundation.h>\n#import <Foundation", false},
        {"@interface A", true},
        {"/**/@class A;", true},
        {"// '\n@import Foundation;", true},
        {"/* it's */ @protocol A", true},
        {"#define NAME @\"name\"", true},
        {"#ifdef __OBJC__\n@class A;\n#else\ntypedef struct A A;\n#endif", true},
        {"  # import <Foundation/Foundation.h>\nvoid build(void);", true},
        {"#include <Foundation/NSObjCRuntime.h>", true},
        {"#import <Plain/Plain.h>\n#import <Macros/Macros.h>", true},
        {"#import <Umbrella/Umbrella.h>", true},
        {"#import <Inner/Inner.h>", false},
        {"#import <PhoneKit/PhoneKit.h>", true},
        {"#import <Plain/Part.h>", true},
        {"#import <Both/Both.h>", false},
        {"#import <Guards/Guards.h>", false},
        {"#import <Else/Else.h>", true},
        {"#import <Ended/Ended.h>", true},
        {"#import <Grouped/Grouped.h>", false},
        {"#import <Compared/Compared.h>", true},
        {"#import <Either/Either.h>", true},
        {"#import <Commented/Commented.h>", true},
        {"#import <Quoted/Quoted.h>", true},
        {"#import <Letters/Letters.h>", false},
        {"#import <Unclosed/Unclosed.h>", true},
        {"#import <Broken/Broken.h>", false},
        {"#import <Further/Further.h>", true},
        {"#import <Foundation/Gone.h>\n#import <sys/types.h>\n#import <Foundation>\n#import </a.h>", false},
    };
    const Language *objc = language_for("a.m");
    const Language *c = language_for("a.c");
    CHECK(objc && c && objc != c);
    test_frameworks_in_background(c, objc);

    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        const char *text = cases[i].text;
        size_t length = strlen(text);
        Buffer *buffer = buffer_new(strdup(text), length);
        const Language *wanted = cases[i].objc ? objc : c;

        if (language_in_bytes("/folder/a.h", text, length) != wanted) {
            fprintf(stderr, "should %sbe Objective-C:\n%s\n", cases[i].objc ? "" : "not ", text);
            CHECK(!"wrong language");
        }

        CHECK(language_in("a.h", buffer, NULL).language == wanted);
        // Everything else goes by its name.
        CHECK(language_in("a.c", buffer, NULL).language == c && language_in("a.m", buffer, NULL).language == objc);
        CHECK(!language_in("a.txt", buffer, NULL).language && !language_in(NULL, buffer, NULL).language);
        buffer_free(buffer);
    }
}

static Buffer *join_code(const Example *examples, size_t count) {
    Buffer *text = buffer_new(NULL, 0);

    for (size_t i = 0; i < count; i++) {
        size_t end = buffer_length(text);
        buffer_replace(text, end, end, "\n", i > 0);
        end = buffer_length(text);
        buffer_replace(text, end, end, examples[i].first, strlen(examples[i].first));
    }

    return text;
}

static bool begins_character(char byte) {
    return ((unsigned char)byte & 0xC0) != 0x80;
}

// The second line has a letter for the kind of each character.
static void test_kinds(const char *path, const Example *examples, size_t count) {
    static const char letters[KIND_COUNT + 1] = ".ks/nftcp";
    Buffer *text = join_code(examples, count);
    Syntax *syntax = syntax_open(language_for(path), text);
    check_tree(syntax, text);
    size_t offset = 0;

    for (size_t i = 0; i < count; i++, offset++) {
        const char *mark = examples[i].second;

        for (const char *code = examples[i].first; *code; code++, offset++) {
            char actual = letters[syntax_kind_at(syntax, offset)];

            if (begins_character(*code)) {
                if (*code != ' ' && actual != *mark) {
                    fprintf(stderr, "%s\n%s\n%s\n%*s should be '%c'\n", path, examples[i].first, examples[i].second,
                            (int)(mark - examples[i].second) + 1, "^", actual);
                    CHECK(!"wrong kind");
                }

                mark += *mark != 0;
            }
        }

        if (*mark) {
            fprintf(stderr, "%s\n%s\n%s\n%*s is past the end\n", path, examples[i].first, examples[i].second,
                    (int)(mark - examples[i].second) + 1, "^");
            CHECK(!"too many marks");
        }
    }

    syntax_close(syntax);
    buffer_free(text);
}

// The second line has a ^ for each place that is inside a string or comment.
static void test_strings_and_comments(const char *path, const Example *examples, size_t count) {
    Buffer *text = join_code(examples, count);
    Syntax *syntax = syntax_open(language_for(path), text);
    size_t offset = 0;

    for (size_t i = 0; i < count; i++) {
        const char *mark = examples[i].second;
        size_t length = strlen(examples[i].first);

        for (size_t j = 0; j <= length; j++, offset++) {
            if (begins_character(examples[i].first[j])) {
                if (in_string_or_comment(syntax, offset) != (*mark == '^')) {
                    fprintf(stderr, "%s\n%s\n%s\n%*s is wrong\n", path, examples[i].first, examples[i].second,
                            (int)(mark - examples[i].second) + 1, "^");
                    CHECK(!"wrong place");
                }

                mark += *mark != 0;
            }
        }

        CHECK(!*mark);
    }

    CHECK(!in_string_or_comment(syntax, offset));
    syntax_close(syntax);
    buffer_free(text);
}

static void test_long_lines(void) {
    static const char part[] = "int a = f(\"b\", 1); /* c */ ";
    size_t size = sizeof part - 1;
    size_t count = (SYNTAX_LIMIT - 1) / size;
    Buffer *text = buffer_new(NULL, 0);

    for (size_t i = 0; i < count; i++) {
        buffer_replace(text, 0, 0, part, size);
    }

    Syntax *syntax = syntax_open(language_for("a.c"), text);
    finish_work();
    check_tree(syntax, text);
    CHECK(syntax->block_count == BLOCK_LIMIT);
    syntax_close(syntax);
    buffer_free(text);
}

static void test_huge_comment(void) {
    static char comment[SYNTAX_LIMIT - 10];
    memset(comment, 'x', sizeof comment);
    memcpy(comment, "int a; //", 9);
    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, comment, sizeof comment);
    seconds_per_look = 0.0004;
    Syntax *syntax = syntax_open(language_for("a.c"), text);
    CHECK(syntax->job);
    finish_work();
    check_tree(syntax, text);
    buffer_replace(text, buffer_length(text), buffer_length(text), "y", 1);
    syntax_update(syntax, text);
    CHECK(syntax->job);
    syntax_close(syntax);
    buffer_free(text);
    finish_work();
    seconds_per_look = 0;
}

static void test_redraws_when_ready(void) {
    seconds_per_look = 1;
    Buffer *text = load("src/app.c");
    Syntax *syntax = syntax_open(language_for("a.c"), text);
    CHECK(syntax->job && syntax_kind_at(syntax, 0) == KIND_TEXT);
    redraws = 0;
    finish_work();
    CHECK(redraws > 0 && syntax_kind_at(syntax, 0) == KIND_KEYWORD);

    // Until the new parse is ready, the old colours move along with the text.
    buffer_replace(text, 0, 0, "\n\n", 2);
    syntax_update(syntax, text);
    CHECK(syntax->job && syntax_kind_at(syntax, 1) == KIND_TEXT && syntax_kind_at(syntax, 2) == KIND_KEYWORD);
    syntax_close(syntax);
    buffer_free(text);
    finish_work();
    seconds_per_look = 0;
}

static void test_split_characters(void) {
    // Written backwards, one byte at a time, so that every byte is a piece of its own.
    static const char code[] = "int 漢字é = 1;";
    Buffer *text = buffer_new(NULL, 0);

    for (size_t i = sizeof code - 1; i > 0; i--) {
        buffer_replace(text, 0, 0, &code[i - 1], 1);
    }

    Syntax *syntax = syntax_open(language_for("a.c"), text);
    CHECK(!ts_node_has_error(ts_tree_root_node(syntax->tree)));
    check_tree(syntax, text);
    syntax_close(syntax);
    buffer_free(text);
}

static void test_too_big(void) {
    static char big[SYNTAX_LIMIT + 1];
    memset(big, ';', sizeof big);
    Buffer *text = buffer_new(NULL, 0);
    Syntax *syntax = syntax_open(language_for("a.c"), text);
    check_tree(syntax, text);
    replace_all(text, big, sizeof big - 1);
    syntax_update(syntax, text);
    check_tree(syntax, text);
    buffer_replace(text, 0, 0, ";", 1);
    syntax_update(syntax, text);
    CHECK(!syntax->tree && !syntax->job);
    replace_all(text, "int a;", 6);
    syntax_update(syntax, text);
    check_tree(syntax, text);

    // It grows too big, and shrinks again, while a parse runs.
    for (int shrinks = 0; shrinks < 2; shrinks++) {
        seconds_per_look = 1;
        replace_all(text, big, sizeof big - 1);
        syntax_update(syntax, text);
        CHECK(syntax->job);
        buffer_replace(text, 0, 0, ";", 1);
        syntax_update(syntax, text);

        if (shrinks) {
            replace_all(text, "int b;", 6);
            syntax_update(syntax, text);
        }

        seconds_per_look = 0;
        finish_work();
        CHECK(!syntax->job && !syntax->tree == !shrinks);
    }

    check_tree(syntax, text);
    syntax_close(syntax);
    buffer_free(text);
}

static void test_close_while_parsing(void) {
    seconds_per_look = 1;

    for (int i = 0; i < 20; i++) {
        Buffer *text = load("src/app.c");
        Syntax *syntax = syntax_open(language_for("a.c"), text);
        CHECK(syntax->job && !syntax->tree);
        buffer_replace(text, 0, 0, "x", 1);
        syntax_update(syntax, text);
        syntax_close(syntax);
        buffer_free(text);
    }

    finish_work();
    seconds_per_look = 0;
}

static void fuzz(uint64_t seed) {
    static const char *const sources[] = {"src/app.c", "src/editor/text/undo.c", "src/view/layout.c", "src/platform/platform.h"};
    static const char *const parts[] = {
        "x", "(", ")", "{", "}", "\"", "'", ";", "\n", "\r\n", "/*", "*/", "// ", "\\", "#if A\n", "\n#endif\n",
        "return 1;", "int f(void) {\n    g();\n}\n", " ", "é", "è", "漢", "\xFF", "\xC3", "\xA9", "->a", ", b", "\t",
        "r#\"", "\"#", "/// a\n", "'a", "`", "${", "</", "=>",
    };
    static const double paces[] = {0, 0.0004, 1};
    enum { COPIES = 5 };
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 3;
    seconds_per_look = paces[random_number(&random) % 3];
    glob_t samples = find_samples();
    size_t source = random_number(&random) % (sizeof sources / sizeof *sources + samples.gl_pathc);
    const char *path = source < samples.gl_pathc ? samples.gl_pathv[source] : sources[source - samples.gl_pathc];
    Buffer *text = load(path);
    Buffer *copies[COPIES] = {buffer_copy(text)};
    Syntax *syntax = syntax_open(language_for(path), text);

    for (int step = 0; step < 80; step++) {
        size_t slot = random_number(&random) % COPIES;
        size_t length = buffer_length(text);
        uint32_t action = random_number(&random) % 12;

        if (action == 0 && slot > 0) {
            buffer_free(copies[slot]);
            copies[slot] = buffer_copy(text);
        } else if (action <= 1 && copies[slot]) {
            buffer_restore(text, copies[slot]);
        } else if (action == 2) {
            buffer_restore(text, copies[0]);
        } else {
            const char *part = parts[random_number(&random) % (sizeof parts / sizeof *parts)];
            char line[200];
            size_t start = random_number(&random) % (length + 1);

            // Its own lines are parts too, so that each language gets code that means something in it.
            if (action == 3 && buffer_length(copies[0]) > 0) {
                size_t number = random_number(&random) % buffer_line_count(copies[0]);
                size_t size = buffer_read(copies[0], buffer_line_start(copies[0], number), sizeof line - 1, line);
                line[size] = 0;
                line[strcspn(line, "\n") + (strchr(line, '\n') != NULL)] = 0;
                part = line;
                start = buffer_line_start(text, buffer_line_at(text, start));
            }

            size_t removed = action < 7 ? random_number(&random) % 40 : 0;
            buffer_replace(text, start, start + (removed < length - start ? removed : length - start), part,
                           strlen(part));
        }

        syntax_update(syntax, text);

        if (random_number(&random) % 3 == 0) {
            finish_one();
        }

        if (random_number(&random) % 4 == 0) {
            finish_work();
            check_tree(syntax, text);
        }

        if (random_number(&random) % 40 == 0) {
            syntax_close(syntax);
            syntax = syntax_open(language_for(path), text);
        }
    }

    syntax_close(syntax);

    for (size_t i = 0; i < COPIES; i++) {
        buffer_free(copies[i]);
    }

    buffer_free(text);
    globfree(&samples);
    finish_work();
    seconds_per_look = 0;
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 20;
    main_thread = pthread_self();
    use_languages("build/home");
    test_languages();
    test_headers();
    test_split_characters();

    for_each_language("colours", test_kinds);
    for_each_language("inside a string or comment", test_strings_and_comments);
    test_long_lines();

    for (int i = 0; i < 2; i++) {
        threaded = i;
        test_too_big();
        test_close_while_parsing();
        test_redraws_when_ready();
        test_huge_comment();
    }

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        threaded = seed % 2;
        fuzz(seed);
    }

    CHECK(background_count > 0 && valid_count > 0);
    printf("syntax: passed, seeds %llu to %llu (%d valid versions, %d parses in the background)\n",
           (unsigned long long)first, (unsigned long long)(first + rounds - 1), valid_count, background_count);
}
