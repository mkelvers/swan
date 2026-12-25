#include "test.h"

#include "syntax/syntax.c"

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
    FILE *file = fopen(path, "rb");
    CHECK(file && fseek(file, 0, SEEK_END) == 0);
    size_t length = (size_t)ftell(file);
    CHECK(length < SYNTAX_LIMIT && fseek(file, 0, SEEK_SET) == 0);
    char *bytes = malloc(length + 1);
    CHECK(fread(bytes, 1, length, file) == length);
    fclose(file);

    return buffer_new(bytes, length);
}

static void replace_all(Buffer *text, const char *with, size_t length) {
    buffer_replace(text, 0, buffer_length(text), with, length);
}

static void test_languages(void) {
    CHECK(language_for("a.c") && language_for("/some/folder/a.b.h") == language_for("a.c"));
    CHECK(!language_for("a.txt") && !language_for("c") && !language_for("a.cc") && !language_for("a.c/b"));
    Buffer *text = buffer_new(NULL, 0);
    CHECK(!syntax_open("a.txt", text) && !syntax_open(NULL, text) && syntax_may_pair(NULL, 0, '('));
    syntax_update(NULL, text);
    syntax_close(NULL);
    buffer_free(text);
}

typedef struct {
    const char *path;
    const char *lines[20][2];
} Example;

static size_t join_lines(const Example *example, char code[1000]) {
    size_t count = 0;
    code[0] = 0;

    for (; example->lines[count][0]; count++) {
        strcat(strcat(code, count > 0 ? "\n" : ""), example->lines[count][0]);
    }

    return count;
}

static const Example kind_examples[] = {
    {"a.c", {
        {"#include <a.h>", "kkkkkkkk sssss"},
        {"#define LIMIT 20", "kkkkkkk ccccc ............."},
        {"#define ADD(a) a", "kkkkkkk fffp.p ............."},
        {"typedef enum { RED, green } Color;", "kkkkkkk kkkk p cccp ..... p tttttp"},
        {"static const char *names[] = {\"é\", 'x'};", "kkkkkk kkkkk tttt ......pp . pssssp ssspp"},
        {"unsigned int run(Color a) {", "tttttttt ttt fffpttttt .p p"},
        {"    // run() twice", "    ////////////////"},
        {"    a.b->go(MAX_2, NULL, 0x1F);", "    .p.ppffpcccccp ccccp nnnnpp"},
        {"    return go(1.5f) == true;", "    kkkkkk ffpnnnnp .. ccccp"},
        {"}", "p"},
    }},
    {"a.rs", {
        {"#[derive(Debug)] // a", "kpkkkkkkptttttpp // /"},
        {"/// b", "/// /"},
        {"pub fn go<'a, T>(x: &'a T) -> Result<u8> {", "kkk kk ffpttp tpp.p .tt tp .. ttttttpttp p"},
        {"    let mut y = Some(MAX_2) == None;", "    kkk kkk . . ttttpcccccp .. ttttp"},
        {"    /* c /* d */ e */", "    // / // / // / //"},
        {"    self.run::<i32>(0x1F, 1.5, true, 'c');", "    kkkkpfffppptttppnnnnp nnnp ccccp ssspp"},
        {"    'out: loop { std::mem::swap(r#\"a\"#); }", "    ttttp kkkk p ...pp...ppffffpsssssspp p"},
        {"    println!(\"{x}\", Shape::Round);", "    ffffffffpsssssp tttttpptttttpp"},
        {"}", "p"},
    }},
    {"a.go", {
        {"package main // a", "kkkkkkk .... // /"},
        {"", ""},
        {"import str \"strings\"", "kkkkkk ... sssssssss"},
        {"", ""},
        {"type Set[T any] struct{ items map[T]bool }", "kkkk tttp. tttp kkkkkkp ..... kkkptptttt p"},
        {"", ""},
        {"func (s *Set[T]) Add(item T) (int, error) {", "kkkk p. .tttptpp fffp.... tp ptttp tttttp p"},
        {"    x := []rune{'a', 0x1F, 1.5, 2i}", "    . .. ppttttpsssp nnnnp nnnp nnp"},
        {"    /* b */ defer s.lock.Unlock()", "    // / // kkkkk .p....pffffffpp"},
        {"    return len(x), fmt.Errorf(`c %d`, nil)", "    kkkkkk fffp.pp ...pffffffpss sssp cccp"},
        {"}", "p"},
        {"", ""},
        {"type Shape interface{ Area() float64 }", "kkkk ttttt kkkkkkkkkp ffffpp ttttttt p"},
    }},
    {"a.ts", {
        {"import { a, type B } from \"c\"; // d", "kkkkkk p .p kkkk c p kkkk sssp // /"},
        {"export const go = async (x: number): Promise<B[]> => {", "kkkkkk kkkkk ff . kkkkk p.p ttttttpp tttttttptppp .. p"},
        {"    if (x === MAX_2 && !this.b?.run(null)) return `a ${x + \"b\"} c`;", "    kk p. ... ccccc .. .kkkkp.ppfffpccccpp kkkkkk ss pp. . sssp ssp"},
        {"    /* e */ const y = new Map<string, B>([[\"f\", /\"g/i]]);", "    // / // kkkkk . . kkk tttpttttttp tppppsssp ssssnpppp"},
        {"};", "pp"},
        {"@Sealed class A extends B { #n = 0x1F; get size() { return 1.5; } }", "ktttttt kkkkk t kkkkkkk c p .. . nnnnp kkk ffffpp p kkkkkk nnnp p p"},
        {"type T = `h-${B}` | keyof typeof y;", "kkkk t . ssspptps . kkkkk kkkkkk .p"},
    }},
};

static void test_kinds(const Example *example) {
    const char *const (*lines)[2] = example->lines;
    static const char letters[KIND_COUNT + 1] = ".ks/nftcp";
    char code[1000];
    size_t count = join_lines(example, code);
    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, code, strlen(code));
    Syntax *syntax = syntax_open(example->path, text);
    check_tree(syntax, text);
    size_t offset = 0;

    for (size_t i = 0; i < count; i++, offset++) {
        for (size_t j = 0; j < strlen(lines[i][0]); j++, offset++) {
            char actual = letters[syntax_kind_at(syntax, offset)];

            if (lines[i][0][j] != ' ' && actual != lines[i][1][j]) {
                fprintf(stderr, "%s\n%*s is '%c', not '%c'\n", lines[i][0], (int)j + 1, "^", actual, lines[i][1][j]);
                CHECK(!"wrong kind");
            }
        }
    }

    syntax_close(syntax);
    buffer_free(text);
    CHECK(syntax_kind_at(NULL, 0) == KIND_TEXT);
}

// A ^ marks each place that is inside a string or comment.
static const Example inside_examples[] = {
    {"a.c", {
        {"f(\"a\" \"b\"\"c\", 'd', L\"e\");", "   ^^  ^^ ^^   ^^   ^^^   "},
        {"g(\"\", \"\\n\"); /**//* a */ h();", "   ^   ^^^    ^^^ ^^^^^^      "},
        {"#include <a.h>", "          ^^^^ "},
        {"i(); // it's", "      ^^^^^^^"},
        {"char c = '';", "          ^  "},
        {"//", " ^^"},
    }},
    {"a.rs", {
        {"/// it's", " ^^^^^^^^"},
        {"f(\"a\", r#\"b\"#, '');", "   ^^   ^^^^^   ^   "},
        {"/* /* a */ b */ g();", " ^^^^^^^^^^^^^^      "},
        {"//! c", " ^^^^^"},
        {"", " "},
        {"/// d", " ^^^^^"},
    }},
    {"a.go", {
        {"f(\"a\", `b\"`, 'c', ``)", "   ^^   ^^^   ^^   ^  "},
        {"/* d */ g()", " ^^^^^^     "},
        {"// it's", " ^^^^^^^"},
        {"", " "},
    }},
    {"a.ts", {
        {"f(`a${b(\"c\")}d`, /\"/);", "   ^^    ^^  ^^   ^^   "},
        {"// it's", " ^^^^^^^"},
    }},
};

static void test_strings_and_comments(const Example *example) {
    const char *const (*lines)[2] = example->lines;
    char code[1000];
    size_t count = join_lines(example, code);
    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, code, strlen(code));
    Syntax *syntax = syntax_open(example->path, text);
    size_t offset = 0;

    for (size_t i = 0; i < count; i++) {
        CHECK(strlen(lines[i][1]) == strlen(lines[i][0]) + 1);

        for (size_t j = 0; j <= strlen(lines[i][0]); j++, offset++) {
            if (in_string_or_comment(syntax, offset) != (lines[i][1][j] == '^')) {
                fprintf(stderr, "%s\n%*s is wrong\n", lines[i][0], (int)j + 1, "^");
                CHECK(!"wrong place");
            }
        }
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

    Syntax *syntax = syntax_open("a.c", text);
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
    Syntax *syntax = syntax_open("a.c", text);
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
    Syntax *syntax = syntax_open("a.c", text);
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

    Syntax *syntax = syntax_open("a.c", text);
    CHECK(!ts_node_has_error(ts_tree_root_node(syntax->tree)));
    check_tree(syntax, text);
    syntax_close(syntax);
    buffer_free(text);
}

static void test_too_big(void) {
    static char big[SYNTAX_LIMIT + 1];
    memset(big, ';', sizeof big);
    Buffer *text = buffer_new(NULL, 0);
    Syntax *syntax = syntax_open("a.c", text);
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
        Syntax *syntax = syntax_open("a.c", text);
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
    static const char *const files[] = {"src/app.c", "src/text/undo.c", "src/view/layout.c", "src/platform.h",
                                        "languages/rust/sample.rs", "languages/go/sample.go", "languages/typescript/sample.ts"};
    static const char *const parts[] = {
        "x", "(", ")", "{", "}", "\"", "'", ";", "\n", "\r\n", "/*", "*/", "// ", "\\", "#if A\n", "\n#endif\n",
        "return 1;", "int f(void) {\n    g();\n}\n", " ", "é", "è", "漢", "\xFF", "\xC3", "\xA9", "->a", ", b", "\t",
        "r#\"", "\"#", "/// a\n", "'a", "fn f() {}\n", "`", "func f() {}\n", "${",
    };
    static const double paces[] = {0, 0.0004, 1};
    enum { COPIES = 5 };
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 3;
    seconds_per_look = paces[random_number(&random) % 3];
    const char *path = files[random_number(&random) % (sizeof files / sizeof *files)];
    Buffer *text = load(path);
    Buffer *copies[COPIES] = {buffer_copy(text)};
    Syntax *syntax = syntax_open(path, text);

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
            size_t start = random_number(&random) % (length + 1);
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
            syntax = syntax_open(path, text);
        }
    }

    syntax_close(syntax);

    for (size_t i = 0; i < COPIES; i++) {
        buffer_free(copies[i]);
    }

    buffer_free(text);
    finish_work();
    seconds_per_look = 0;
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 20;
    main_thread = pthread_self();
    test_languages();
    test_split_characters();

    for (size_t i = 0; i < sizeof kind_examples / sizeof *kind_examples; i++) {
        test_kinds(&kind_examples[i]);
    }

    for (size_t i = 0; i < sizeof inside_examples / sizeof *inside_examples; i++) {
        test_strings_and_comments(&inside_examples[i]);
    }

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
