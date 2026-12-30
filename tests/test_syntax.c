#include "examples.h"

#include "language/syntax/moving.c"
#include "language/syntax/parsing.c"
#include "language/syntax/short_code.c"
#include "language/syntax/syntax.c"

#include <ctype.h>
#include <math.h>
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
static atomic_int background_count;
static int valid_count;
static int part_count;
static int redraws;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static pthread_t main_thread;
static double now;
static double seconds_per_look;
static double background_seconds_per_look;

double platform_time(void) {
    if (!pthread_equal(pthread_self(), main_thread)) {
        return 0;
    }

    return now += seconds_per_look;
}

bool platform_read(const char *path, char **bytes, size_t *length, FileStamp *stamp, char error[ERROR_LIMIT]) {
    *bytes = read_file(path, length);

    return true;
}

FileStamp platform_stamp(const char *path) {
    return (FileStamp){.file = access(path, F_OK) == 0};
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
        seconds_per_look = background_seconds_per_look;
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
        syntax_frame_drawn();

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
    kept.missing = kept.can_wait = false;
    size_t count = length > 0 ? find_matches(syntax, 0, length) : 0;
    bool complete = !kept.missing;

    for (size_t i = 0; i < count; i++) {
        Match match = syntax->matches[i];

        if (match.kind != CODE) {
            memset(expected + match.start, match.kind, match.end - match.start);
        }
    }

    for (size_t i = 0; i < length; i++) {
        CHECK(!complete || syntax_kind_at(syntax, i) == expected[i]);
        CHECK(!complete || syntax_kind_now(syntax, i) == expected[i]);
    }

    size_t bytes = 0;

    for (size_t i = 0; i < syntax->block_count; i++) {
        const Block *block = &syntax->blocks[(syntax->oldest_block + i) % BLOCK_LIMIT];
        bytes += block->end - block->start;
    }

    CHECK(syntax->block_bytes == bytes);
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
    CHECK(!ts_node_has_changes(root));
    // The grammar for YAML can give up before the end of broken code.
    CHECK(ts_node_end_byte(root) == buffer_length(text) || ts_node_has_error(root));
    CHECK(ts_node_has_error(root) == ts_node_has_error(expected));

    // Tree-sitter may explain broken code differently depending on the edits before it.
    if (!ts_node_has_error(expected)) {
        // Markdown such as ***a*** can be read in two ways, and both are right.
        CHECK(same_nodes(root, expected) || strcmp(syntax->language->name, "markdown_inline") == 0);
        valid_count++;
    }

    check_kinds(syntax, text);
    ts_tree_delete(fresh);
    ts_parser_delete(parser);
    free(bytes);

    // With more parts than it keeps, looking at one can close another.
    if (syntax->part_count == PART_LIMIT) {
        return;
    }

    // Looking for the colours is what opens the parts, and has them parsed.
    finish_work();
    check_kinds(syntax, text);

    for (size_t i = 0; i < syntax->part_count; i++) {
        const Part *part = &syntax->parts[i];

        if (part->current) {
            CHECK(buffer_length(part->syntax->text) == part->end - part->start);
            check_tree(part->syntax, part->syntax->text);
            part_count++;
        }
    }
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
    CHECK(language_for("a.c") && language_for("/some/folder/a.b.h") == language_for("a.m"));
    CHECK(language_for("a.m") != language_for("a.c"));
    CHECK(!language_for("a.txt") && !language_for("c") && !language_for("a.cc") && !language_for("a.c/b"));
    Buffer *text = buffer_new(NULL, 0);
    CHECK(!syntax_open("a.txt", text) && !syntax_open(NULL, text) && syntax_may_pair(NULL, 0, '('));
    syntax_update(NULL, text);
    syntax_close(NULL);
    buffer_free(text);
}

static int problems;

static void hear(const char *name, const char *problem) {
    (void)name;
    (void)problem;
    problems++;
}

static void test_prepared_ahead(void) {
    enum { COUNT = 3 };
    size_t count;
    Language *languages = languages_all(&count);
    CHECK(count > COUNT);

    for (size_t i = 0; i < COUNT; i++) {
        prepare_ahead(&languages[i]);
    }

    finish_work();

    for (size_t i = 0; i < COUNT; i++) {
        CHECK(languages[i].ahead && !languages[i].rules);
        CHECK(prepare_language(&languages[i]) && !languages[i].ahead);
    }

    Language late = languages[0];
    late.prepared = false;
    prepare_ahead(&late);
    CHECK(prepare_language(&late));
    const struct TSQuery *rules = late.rules;
    finish_work();
    CHECK(late.rules == rules && !late.ahead);
    late.prepared = false;
    prepare_ahead(&late);
    finish_work();
    CHECK(late.ahead);
    late.prepared = true;
    prepare_ahead(&late);
    finish_work();
    CHECK(!late.ahead);

    Language broken = languages[0];
    broken.folder = "build/no such folder";
    broken.prepared = false;
    broken.rules = NULL;
    languages_report_to(hear);
    prepare_ahead(&broken);
    finish_work();
    CHECK(broken.ahead && problems == 0);
    CHECK(!prepare_language(&broken) && !prepare_language(&broken) && problems == 1);
    languages_report_to(NULL);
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
    Syntax *syntax = syntax_open(path, text);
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
    Syntax *syntax = syntax_open(path, text);
    const Language *language;
    size_t offset = 0;

    for (size_t i = 0; i < count; i++) {
        const char *mark = examples[i].second;
        size_t length = strlen(examples[i].first);

        for (size_t j = 0; j <= length; j++, offset++) {
            if (begins_character(examples[i].first[j])) {
                if (in_string_or_comment(syntax, offset, &language) != (*mark == '^')) {
                    fprintf(stderr, "%s\n%s\n%s\n%*s is wrong\n", path, examples[i].first, examples[i].second,
                            (int)(mark - examples[i].second) + 1, "^");
                    CHECK(!"wrong place");
                }

                mark += *mark != 0;
            }
        }

        CHECK(!*mark);
    }

    CHECK(!in_string_or_comment(syntax, offset, &language));
    syntax_close(syntax);
    buffer_free(text);
}

// Colours are kept for as many pieces of long lines, and for as much text of short ones, as there is room for.
static void test_kept_blocks(void) {
    static const char part[] = "int a = f(\"b\", 1); /* c */ ";
    size_t size = sizeof part - 1;
    size_t count = (SYNTAX_LIMIT - 1) / (size + 1);

    for (int lines = 0; lines < 2; lines++) {
        Buffer *text = buffer_new(NULL, 0);

        for (size_t i = 0; i < count; i++) {
            buffer_replace(text, 0, 0, "\n", (size_t)lines);
            buffer_replace(text, 0, 0, part, size);
        }

        Syntax *syntax = syntax_open("a.c", text);
        finish_work();
        check_tree(syntax, text);
        CHECK(syntax->block_bytes <= BLOCKS_BYTES);
        CHECK(lines ? syntax->block_bytes + BLOCK_BYTES > BLOCKS_BYTES : syntax->block_count == BLOCK_LIMIT);
        syntax_close(syntax);
        buffer_free(text);
    }
}

// Otherwise a frame would look up more of the long lines than what is in sight.
static void test_short_line_between_long(void) {
    static const char comment[] = "/* c */\n";
    Buffer *text = buffer_new(NULL, 0);

    for (int i = 0; i < 9; i++) {
        buffer_replace(text, 0, 0, "\n", 1);

        for (int j = 0; j < 100; j++) {
            buffer_replace(text, 0, 0, "f(1); ", 6);
        }

        buffer_replace(text, 0, 0, comment, sizeof comment - 1);
    }

    Syntax *syntax = syntax_open("a.c", text);
    finish_work();
    CHECK(syntax_kind_at(syntax, buffer_line_start(text, 8)) == KIND_COMMENT);
    CHECK(syntax->block_bytes == sizeof comment - 1);
    check_tree(syntax, text);
    syntax_close(syntax);
    buffer_free(text);
}

static void test_edit_in_short_code(void) {
    static const char paragraph[] = "Some *slanted* text\n";
    Buffer *text = buffer_new(NULL, 0);
    buffer_replace(text, 0, 0, paragraph, sizeof paragraph - 1);
    Syntax *syntax = syntax_open("a.md", text);
    finish_work();
    seconds_per_look = 1;

    // It has its new colours at once, although the parse of the file isn't ready.
    for (int i = 0; i < 4; i++) {
        CHECK((syntax_kind_at(syntax, 7) == KIND_TEXT) == i % 2);
        buffer_replace(text, 5, 6, i % 2 ? "*" : " ", 1);
        syntax_update(syntax, text);
        CHECK(syntax->job);
    }

    syntax_close(syntax);
    buffer_free(text);
    finish_work();
    seconds_per_look = 0;
}

static size_t count_short_code(void) {
    size_t count = 0;

    for (size_t i = 0; i < SHORT_CODE_LISTS; i++) {
        for (const ShortCode *code = kept.lists[i]; code; code = code->next) {
            count++;
        }
    }

    return count;
}

static void forget_short_code(void) {
    finish_work();

    while (kept.oldest) {
        forget(kept.oldest);
    }

    CHECK(kept.bytes == 0 && count_short_code() == 0);
    syntax_frame_drawn();
    finish_work();
}

static void test_same_short_code(void) {
    static const char file[] = "> ```html\n> <i\n> a=\"1\">\n\n```css\n<i\n> a=\"1\">\n```\n\n```html\n<i\n> a=\"1\">\n";
    Buffer *text = buffer_new(NULL, 0);
    buffer_replace(text, 0, 0, file, sizeof file - 1);
    forget_short_code();
    Syntax *syntax = syntax_open("a.md", text);
    finish_work();
    syntax_kind_at(syntax, 0);
    finish_work();

    // The same text has an attribute, or ends the tag if the > is a part of the code.
    Kind quoted = syntax_kind_at(syntax, (size_t)(strchr(file, 'a') - file));
    CHECK(quoted != syntax_kind_at(syntax, (size_t)(strrchr(file, 'a') - file)));
    CHECK(count_short_code() == 3);
    syntax_close(syntax);
    buffer_free(text);
    finish_work();
}

static void check_paragraphs(Syntax *syntax, const Buffer *text, bool all) {
    size_t colored = 0;
    size_t count = buffer_line_count(text) / 2;

    for (size_t i = 0; i < count; i++) {
        colored += syntax_kind_at(syntax, buffer_line_start(text, i * 2) + 8) != KIND_TEXT;
    }

    CHECK(colored > 0 && (colored == count) == all);
}

static Buffer *paragraphs(int first, int count) {
    Buffer *text = buffer_new(NULL, 0);

    for (int i = 0; i < count; i++) {
        char paragraph[40];
        snprintf(paragraph, sizeof paragraph, "%04d so *slanted* text\n\n", first + i);
        buffer_replace(text, 0, 0, paragraph, strlen(paragraph));
    }

    return text;
}

static void change_first(Syntax *syntax, Buffer *text, int number) {
    char word[24];
    snprintf(word, sizeof word, "x%05d *a*", number);
    buffer_replace(text, 0, buffer_line_end(text, 0), word, strlen(word));
    syntax_update(syntax, text);
}

// Returns how many of them had their colours.
static int draw_paragraphs(Syntax *syntax, const Buffer *text, int first, int count) {
    int colored = 0;

    for (int i = first; i < first + count; i++) {
        colored += syntax_kind_at(syntax, buffer_line_start(text, (size_t)i * 2) + 8) != KIND_TEXT;
    }

    syntax_frame_drawn();

    return colored;
}

static int draw_both(Syntax *a, const Buffer *a_text, Syntax *b, const Buffer *b_text) {
    int colored = 0;

    for (size_t i = 0; i < buffer_line_count(a_text) / 2; i++) {
        colored += syntax_kind_at(a, buffer_line_start(a_text, i * 2) + 8) != KIND_TEXT;
    }

    return colored + draw_paragraphs(b, b_text, 0, (int)buffer_line_count(b_text) / 2);
}

// What is in sight can be more than fits. It has its colours after a few frames, and then nothing is left to do.
static void settle(Syntax *syntax, const Buffer *text, int first, int count) {
    for (int i = 0; i < 4; i++) {
        draw_paragraphs(syntax, text, first, count);
        finish_work();
    }

    redraws = 0;
    CHECK(draw_paragraphs(syntax, text, first, count) == count);
    finish_work();
    CHECK(redraws == 0);
}

static void test_short_code_forgotten(void) {
    enum { COUNT = 900, IN_SIGHT = 300, MOST = SHORT_CODE_BYTES + BLOCK_LINES * 200 };
    Buffer *text = paragraphs(0, COUNT);
    forget_short_code();
    Syntax *syntax = syntax_open("a.md", text);
    finish_work();
    seconds_per_look = PARSE_SECONDS * 0.8;
    CHECK(draw_paragraphs(syntax, text, 0, IN_SIGHT) < IN_SIGHT);

    // The rest is left to the background, also when a part of it is done.
    if (!threaded) {
        CHECK(finish_one() && waiting);
        double before = now;
        draw_paragraphs(syntax, text, 0, IN_SIGHT);
        CHECK(now == before);
    }

    settle(syntax, text, 0, IN_SIGHT);
    CHECK(kept.bytes > SHORT_CODE_BYTES * 2);

    for (int i = 0; i < 20; i++) {
        change_first(syntax, text, i);
        CHECK(draw_paragraphs(syntax, text, 0, IN_SIGHT) == IN_SIGHT);
        finish_work();
    }

    for (int first = 0; first < COUNT; first += IN_SIGHT) {
        settle(syntax, text, first, IN_SIGHT);
    }

    // The colours at the top are still known, but not what they were made of.
    size_t forgotten = kept.forgotten;
    CHECK(forgotten > 0 && draw_paragraphs(syntax, text, 0, IN_SIGHT) == IN_SIGHT);
    finish_work();
    settle(syntax, text, 0, IN_SIGHT);
    change_first(syntax, text, 0);
    CHECK(draw_paragraphs(syntax, text, 0, IN_SIGHT) == IN_SIGHT);

    for (int first = 0; first < COUNT; first += 5) {
        settle(syntax, text, first, 5);
        CHECK(first < IN_SIGHT || kept.bytes < MOST);
    }

    for (int i = 1; i < 300; i++) {
        change_first(syntax, text, i);
        draw_paragraphs(syntax, text, 0, 5);
        CHECK(kept.bytes < MOST);
    }

    // Most of what is in sight was there before the view moved.
    settle(syntax, text, 0, IN_SIGHT);

    for (int first = 0; first < 100; first += 25) {
        draw_paragraphs(syntax, text, first, IN_SIGHT);
        finish_work();
        background_count = 0;
        draw_paragraphs(syntax, text, first, IN_SIGHT);
        CHECK(background_count == 0);
    }

    change_first(syntax, text, 0);
    CHECK(draw_paragraphs(syntax, text, 75, IN_SIGHT) == IN_SIGHT);

    // The background can be far behind.
    for (int first = 0; first < COUNT; first += 50) {
        draw_paragraphs(syntax, text, first, 50);
    }

    seconds_per_look = 0;
    finish_work();
    syntax_close(syntax);
    buffer_free(text);
}

// Many open files keep no more than one, and one that comes into sight again has its colours at once.
static void test_short_code_of_files(void) {
    enum { FILES = 6, COUNT = 900, IN_SIGHT = 50, MOST = SHORT_CODE_BYTES + BLOCK_LINES * 200 };
    Buffer *texts[FILES];
    Syntax *files[FILES];
    forget_short_code();
    seconds_per_look = PARSE_SECONDS * 0.8;

    for (int i = 0; i < FILES; i++) {
        texts[i] = paragraphs(COUNT * i, COUNT);
        files[i] = syntax_open("a.md", texts[i]);
        finish_work();

        for (int first = 0; first < COUNT; first += IN_SIGHT) {
            change_first(files[i], texts[i], i);
            settle(files[i], texts[i], (first + i * 150) % COUNT, IN_SIGHT);
            CHECK(kept.bytes < MOST);
        }

        draw_paragraphs(files[i], texts[i], 0, IN_SIGHT);
        finish_work();
        settle(files[i], texts[i], 0, IN_SIGHT);
    }

    for (int i = 0; i < FILES * 3; i++) {
        Syntax *file = files[i % FILES];
        const Buffer *text = texts[i % FILES];
        double before = now;
        CHECK(draw_paragraphs(file, text, 0, IN_SIGHT) == IN_SIGHT && now == before);

        // A key can come before the background is done.
        if (i < FILES) {
            seconds_per_look = 0;
            change_first(file, texts[i % FILES], FILES + i);
            CHECK(draw_paragraphs(file, text, 0, IN_SIGHT) == IN_SIGHT);
            seconds_per_look = PARSE_SECONDS * 0.8;
        }

        finish_work();
        settle(file, text, 0, IN_SIGHT);
        CHECK(kept.bytes < MOST);
    }

    for (int i = 0; i < FILES; i++) {
        syntax_close(files[i]);
        buffer_free(texts[i]);
    }

    seconds_per_look = 0;
}

// An old text beside the one you type in never changes, and must not keep all that you typed.
static void test_short_code_beside_other(void) {
    enum { IN_SIGHT = 50, MOST = SHORT_CODE_BYTES * 2 + BLOCK_LINES * 200 };
    Buffer *old_text = paragraphs(0, IN_SIGHT);
    Buffer *text = paragraphs(0, IN_SIGHT);
    forget_short_code();
    Syntax *old = syntax_open("a.md", old_text);
    Syntax *syntax = syntax_open("a.md", text);
    finish_work();
    change_first(old, old_text, 99999);

    for (size_t i = 0, first = kept.added; kept.added - first < SHORT_CODE_BYTES * 8; i++) {
        change_first(syntax, text, (int)i);
        CHECK(draw_both(old, old_text, syntax, text) == IN_SIGHT * 2 && kept.bytes < MOST);
    }

    // What is in sight again is needed from then on, however long ago it was used.
    size_t before = kept.added;

    for (int i = 0; kept.added - before < SHORT_CODE_BYTES * 2 / 3; i++) {
        change_first(syntax, text, i);
        draw_paragraphs(syntax, text, 0, IN_SIGHT);
    }

    draw_both(old, old_text, syntax, text);
    seconds_per_look = PARSE_SECONDS * 0.8;

    for (int i = 0; i < 20; i++) {
        change_first(old, old_text, i);
        CHECK(draw_both(old, old_text, syntax, text) == IN_SIGHT * 2);
    }

    seconds_per_look = 0;
    finish_work();
    syntax_close(old);
    syntax_close(syntax);
    buffer_free(old_text);
    buffer_free(text);
}

// Going to another tab updates a file that hasn't changed, and code in one language never waits for any other.
static void test_colours_stay(void) {
    Buffer *text = paragraphs(0, 300);
    Buffer *plain_text = buffer_new(NULL, 0);
    replace_all(plain_text, "int a = 1;\n", 11);
    forget_short_code();
    Syntax *syntax = syntax_open("a.md", text);
    Syntax *plain = syntax_open("a.c", plain_text);
    finish_work();
    CHECK(syntax_kind_at(plain, 0) != KIND_TEXT);
    settle(syntax, text, 0, 50);
    settle(syntax, text, 100, 50);
    size_t count = syntax->block_count;
    CHECK(draw_paragraphs(syntax, text, 0, 50) == 50 && syntax->block_count == count);
    forget_short_code();
    seconds_per_look = 1;
    syntax_update(syntax, text);
    CHECK(draw_paragraphs(syntax, text, 0, 50) == 50);
    CHECK(syntax_kind_at(plain, 0) != KIND_TEXT && plain->block_count == 1);
    seconds_per_look = 0;
    finish_work();
    syntax_close(syntax);
    syntax_close(plain);
    buffer_free(text);
    buffer_free(plain_text);
}

// Swan knows that it is in a string, even if many keys come before the next frame.
static void test_typing_in_short_code(void) {
    enum { INSIDE = 19 };
    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, "<script>let a = 'hello';</script>\n", 34);
    Syntax *syntax = syntax_open("a.html", text);
    finish_work();
    seconds_per_look = PARSE_SECONDS * 0.8;

    for (int i = 0; i < 10; i++) {
        syntax_kind_at(syntax, 0);
        CHECK(i % 2 ? !syntax_may_pair(syntax, INSIDE, '(') : syntax_kind_now(syntax, INSIDE - 1) == KIND_STRING);
        CHECK(!kept.needed);
        buffer_replace(text, INSIDE, INSIDE, "x", 1);
        syntax_update(syntax, text);
    }

    seconds_per_look = 0;
    finish_work();
    CHECK(!syntax_may_pair(syntax, INSIDE, '(') && syntax_kind_at(syntax, INSIDE) == KIND_STRING);
    syntax_close(syntax);
    buffer_free(text);
    finish_work();
}

static void test_short_code_in_long(void) {
    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, "```html\n", 8);

    for (int i = 0; i < 20; i++) {
        char line[40];
        snprintf(line, sizeof line, "<style>a { top: %dpx }</style>\n", i);
        buffer_replace(text, buffer_length(text), buffer_length(text), line, strlen(line));
    }

    forget_short_code();
    Syntax *syntax = syntax_open("a.md", text);
    finish_work();
    seconds_per_look = PARSE_SECONDS * 0.8;
    syntax_kind_at(syntax, 0);
    finish_work();
    syntax_kind_at(syntax, 0);
    syntax_frame_drawn();
    CHECK(syntax->part_count == 1 && waiting);
    finish_work();
    seconds_per_look = 0;
    size_t length = buffer_length(text);
    unsigned char *kinds = malloc(length);

    for (size_t i = 0; i < length; i++) {
        kinds[i] = (unsigned char)syntax_kind_at(syntax, i);
    }

    check_kinds(syntax, text);
    forget_blocks(syntax);

    for (size_t i = 0; i < length; i++) {
        CHECK(syntax_kind_at(syntax, i) == kinds[i]);
    }

    free(kinds);
    syntax_close(syntax);
    buffer_free(text);
    finish_work();
}

// Each paragraph is parsed once, whatever happens around it, and what takes long in the background.
static void test_short_code_kept(void) {
    enum { COUNT = 40, SIZE = 25 };
    Buffer *text = buffer_new(NULL, 0);

    for (int i = 0; i < COUNT; i++) {
        char paragraph[SIZE + 1];
        snprintf(paragraph, sizeof paragraph, "%02d some *slanted* text\n\n", i);
        buffer_replace(text, 0, 0, paragraph, strlen(paragraph));
    }

    Buffer *before = buffer_copy(text);
    forget_short_code();
    Syntax *syntax = syntax_open("a.md", text);
    finish_work();
    seconds_per_look = PARSE_SECONDS * 0.8;
    redraws = 0;
    check_paragraphs(syntax, text, false);
    finish_work();
    CHECK(redraws > 0);
    check_paragraphs(syntax, text, true);
    seconds_per_look = 0;
    CHECK(count_short_code() == COUNT);

    buffer_replace(text, 0, 0, "One *more* here\n\n", 17);
    syntax_update(syntax, text);
    check_paragraphs(syntax, text, true);
    CHECK(count_short_code() == COUNT + 1);
    buffer_restore(text, before);
    syntax_update(syntax, text);
    check_paragraphs(syntax, text, true);
    CHECK(count_short_code() == COUNT + 1);

    syntax_close(syntax);

    // Closing it doesn't wait for the background.
    forget_short_code();
    syntax = syntax_open("a.md", before);
    finish_work();
    seconds_per_look = PARSE_SECONDS * 0.8;
    check_paragraphs(syntax, before, false);
    syntax_close(syntax);
    seconds_per_look = 0;
    finish_work();
    buffer_free(before);
    buffer_free(text);
}

static void test_huge_comment(void) {
    static char comment[SYNTAX_LIMIT - 10];
    memset(comment, 'x', sizeof comment);
    memcpy(comment, "int a; //", 9);
    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, comment, sizeof comment);
    seconds_per_look = PARSE_SECONDS * 0.8;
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

static void expect_kinds(Syntax *syntax, const Buffer *text, const char *code, Kind kind) {
    char *bytes = flatten(text);
    bytes[buffer_length(text)] = 0;
    const char *found = strstr(bytes, code);
    CHECK(found && syntax_kind_at(syntax, (size_t)(found - bytes)) == kind);
    free(bytes);
}

static void draw(Syntax *syntax, const Buffer *text) {
    for (size_t i = 0; i < buffer_length(text); i++) {
        syntax_kind_at(syntax, i);
    }
}

// Code that is too long to be parsed while drawing gets its colours a moment later, and keeps them after that.
static void test_long_code(void) {
    static const char begin[] = "<p class=\"a\">b</p>\n<script>\n";
    static const char middle[] = "</script>\n<script>\nlet other;\n</script>\n<style>\n";
    Buffer *text = buffer_new(NULL, 0);

    for (int i = 0; i < 40; i++) {
        buffer_replace(text, 0, 0, "a { b: 1; }\n", 12);
    }

    buffer_replace(text, 0, 0, middle, sizeof middle - 1);

    for (int i = 0; i < 40; i++) {
        buffer_replace(text, 0, 0, "const a = 1;\n", 13);
    }

    buffer_replace(text, 0, 0, begin, sizeof begin - 1);
    buffer_replace(text, buffer_length(text), buffer_length(text), "</style>\n", 9);
    seconds_per_look = 1;
    Syntax *syntax = syntax_open("a.html", text);
    finish_work();
    expect_kinds(syntax, text, "const", KIND_TEXT);
    redraws = 0;
    finish_work();
    CHECK(redraws > 0);
    expect_kinds(syntax, text, "const", KIND_KEYWORD);
    expect_kinds(syntax, text, "let", KIND_KEYWORD);
    check_tree(syntax, text);
    CHECK(syntax->part_count == 2);

    // They move along with an edit before them, and with one inside, until the new parse is ready.
    size_t places[] = {0, 2 + sizeof begin - 1 + 13};

    for (size_t i = 0; i < 2; i++) {
        buffer_replace(text, places[i], places[i], "\n\n", 2);
        syntax_update(syntax, text);
        expect_kinds(syntax, text, "const", KIND_KEYWORD);
        finish_work();
        expect_kinds(syntax, text, "const", KIND_KEYWORD);
        check_tree(syntax, text);
        CHECK(syntax->part_count == 2);
    }

    // Closing stops the parses of the parts too.
    buffer_replace(text, places[1], places[1], "let c;", 6);
    syntax_update(syntax, text);
    finish_work();
    expect_kinds(syntax, text, "let c", KIND_TEXT);
    syntax_close(syntax);
    finish_work();
    buffer_free(text);
    seconds_per_look = 0;
}

// Drawing can finish the parse of a part at once, instead of in the background.
static void test_typing_in_long_code(void) {
    static const char begin[] = "<script>\n";
    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, "</script>\n", 10);

    for (int i = 0; i < 40; i++) {
        buffer_replace(text, 0, 0, "const a = 1;\n", 13);
    }

    buffer_replace(text, 0, 0, begin, sizeof begin - 1);
    Syntax *syntax = syntax_open("a.html", text);
    size_t place = sizeof begin - 1 + strlen("const a");

    for (size_t i = 0; i < 10; i++) {
        draw(syntax, text);
        CHECK(syntax->part_count == 1 && syntax->parts[0].syntax->tree && !syntax->parts[0].syntax->job);
        expect_kinds(syntax, text, "const", KIND_KEYWORD);
        buffer_replace(text, place + i, place + i, "b", 1);
        syntax_update(syntax, text);
    }

    check_tree(syntax, text);
    syntax_close(syntax);
    buffer_free(text);
    finish_work();
}

// Code in a list or in Markdown in Markdown must not go on for ever.
static void test_deep_code(void) {
    static const char code[] = "````md\n```md\n~~~md\n~~~~html\n<script>let a;</script>\n~~~~\n~~~\n```\n````\n";
    Buffer *text = buffer_new(memcpy(malloc(sizeof code), code, sizeof code), sizeof code - 1);
    Syntax *syntax = syntax_open("a.md", text);
    finish_work();
    check_tree(syntax, text);
    syntax_close(syntax);
    buffer_free(text);
}

static void change_all(Syntax *syntax, Buffer *text, const char *with) {
    replace_all(text, with, strlen(with));
    syntax_update(syntax, text);
    CHECK(syntax->job);
}

// A typo can keep Tree-sitter busy for minutes. That must end once the typo is gone, but not because of typing on.
static void test_edits_during_a_parse(void) {
    static const struct {
        const char *opened;
        const char *parsed;
        const char *parsing;
        const char *after; // Or NULL to undo everything at once.
        bool stops;
    } cases[] = {
        {"int a;", "int a;", "int a;(", "int a;", true},
        {"int a;", "int a;", "int a", "int a;", true},
        {"int a;", "int ab;", "int ab;(", "int ab;", true},
        {"int a;", "int abc;", "int abc(;", "int a;", true},
        {"int a; /*b", "int a; /*", "int a; /", NULL, true},
        {"int abc;", "int x;", "int x(;", NULL, true},
        {"int a;", "int a;", "int ab;", "int abc;", false},
        {"int a;", "int a;", "int a", "int ", false},
        {"int a;", "int a;", "int k;", "int か;", false},
        {"int a;", "int a;", "int ab;", "int k;", false},
        {"int a;", "int abc;", "int abcd;", "int k;", false},
    };

    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        Buffer *text = buffer_new(NULL, 0);
        replace_all(text, cases[i].opened, strlen(cases[i].opened));
        Buffer *opened = buffer_copy(text);
        Syntax *syntax = syntax_open("a.c", text);
        replace_all(text, cases[i].parsed, strlen(cases[i].parsed));
        syntax_update(syntax, text);
        CHECK(!syntax->job);
        seconds_per_look = 1;
        change_all(syntax, text, cases[i].parsing);

        if (cases[i].after) {
            change_all(syntax, text, cases[i].after);
        } else {
            buffer_restore(text, opened);
            syntax_update(syntax, text);
        }

        redraws = 0;
        finish_one();
        CHECK((redraws == 0) == cases[i].stops);

        // Making the same change again doesn't stop the next parse too.
        change_all(syntax, text, cases[i].parsing);
        finish_one();
        CHECK(redraws > 0);
        finish_work();
        check_tree(syntax, text);
        syntax_close(syntax);
        buffer_free(opened);
        buffer_free(text);
        finish_work();
        seconds_per_look = 0;
    }
}

static void test_undo_of_one_unparsed_edit(void) {
    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, "int a;", 6);
    Syntax *syntax = syntax_open("a.c", text);
    seconds_per_look = 1;
    change_all(syntax, text, "int ab;");
    change_all(syntax, text, "int abc;");
    Buffer *before = buffer_copy(text);
    change_all(syntax, text, "int abc(;");
    finish_one();
    buffer_restore(text, before);
    syntax_update(syntax, text);
    redraws = 0;
    finish_one();
    CHECK(redraws == 0);
    finish_work();
    check_tree(syntax, text);
    syntax_close(syntax);
    buffer_free(before);
    buffer_free(text);
    finish_work();
    seconds_per_look = 0;
}

static void test_parse_reaches_limit(void) {
    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, "int a;", 6);
    Syntax *syntax = syntax_open("a.c", text);
    seconds_per_look = 1;
    background_seconds_per_look = LIMIT_SECONDS * 2;
    buffer_replace(text, 0, 0, "\n(", 2);
    syntax_update(syntax, text);
    CHECK(syntax->job);
    finish_one();
    CHECK(!syntax->job && syntax_kind_at(syntax, 1) == KIND_TEXT && syntax_kind_at(syntax, 2) == KIND_TYPE);
    syntax_update(syntax, text);
    CHECK(!syntax->job);

    buffer_replace(text, 0, 0, "(", 1);
    syntax_update(syntax, text);
    buffer_replace(text, 0, 0, "\n", 1);
    syntax_update(syntax, text);
    finish_one();
    CHECK(syntax->job);
    background_seconds_per_look = 0;
    finish_work();
    check_tree(syntax, text);
    syntax_close(syntax);

    background_seconds_per_look = LIMIT_SECONDS * 2;
    syntax = syntax_open("a.c", text);
    finish_work();
    CHECK(!syntax->tree && !syntax->job && syntax_kind_at(syntax, 4) == KIND_TEXT);
    background_seconds_per_look = 0;
    buffer_replace(text, 0, 4, "", 0);
    syntax_update(syntax, text);
    finish_work();
    check_tree(syntax, text);
    CHECK(syntax_kind_at(syntax, 0) == KIND_TYPE);
    syntax_close(syntax);
    buffer_free(text);
    finish_work();
    seconds_per_look = 0;
}

static void test_limit_at_gap(void) {
    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, "let b = [];", 11);

    for (size_t i = 0; i < 4 * MANY_NODES; i++) {
        buffer_replace(text, 9, 9, "1,", 2);
    }

    Syntax *syntax = syntax_open("a.js", text);
    finish_work();
    seconds_per_look = 1;
    background_seconds_per_look = LIMIT_SECONDS * 2;
    buffer_replace(text, 8, 9 + 8 * MANY_NODES, "", 0);
    syntax_update(syntax, text);
    finish_one();
    CHECK(syntax->newest && !syntax->job);
    syntax_update(syntax, text);
    CHECK(!syntax->job);
    seconds_per_look = 0;
    background_seconds_per_look = 0;
    syntax_close(syntax);
    buffer_free(text);
}

// Each step back is an older text, but only the first of them undoes what is being parsed.
static void test_undo_held_down(void) {
    static const char *const texts[] = {"int a;", "int b;", "int c;"};
    Buffer *steps[3];
    Buffer *text = buffer_new(NULL, 0);

    for (size_t i = 0; i < 3; i++) {
        replace_all(text, texts[i], strlen(texts[i]));
        steps[i] = buffer_copy(text);
    }

    Syntax *syntax = syntax_open("a.c", text);
    seconds_per_look = 1;
    change_all(syntax, text, "int c;(");
    redraws = 0;

    for (size_t i = 2; i-- > 0;) {
        CHECK(redraws == 0);
        buffer_restore(text, steps[i]);
        syntax_update(syntax, text);
        finish_one();
    }

    CHECK(redraws > 0);
    finish_work();
    check_tree(syntax, text);
    syntax_close(syntax);

    for (size_t i = 0; i < 3; i++) {
        buffer_free(steps[i]);
    }

    buffer_free(text);
    finish_work();
    seconds_per_look = 0;
}

static void move_by_hand(Syntax *syntax, const Buffer *text) {
    move_tree(syntax->tree, syntax->text, text);
    set_text(syntax, buffer_copy(text));
    forget_blocks(syntax);
}

// Until the new parse is ready, the colours around the gap are those of a tree that was moved along with each edit.
static void check_around_gap(Syntax *syntax, Syntax *moved, const Buffer *text) {
    size_t length = buffer_length(text);
    // The rules can read what was cut as it is now or as it was. A string can go on for lines, but only its spaces differ.
    size_t start = buffer_line_start(text, buffer_line_at(text, syntax->gap.start));
    size_t end = buffer_line_end(text, buffer_line_at(text, syntax->gap.new_end));

    for (size_t i = 0; i < length; i++) {
        char byte;
        buffer_read(text, i, 1, &byte);
        bool compared = (i < start || i >= end) && !isspace((unsigned char)byte);
        CHECK(!compared || syntax_kind_at(syntax, i) == syntax_kind_at(moved, i));
        CHECK(!compared || i % 64 > 0 || syntax_may_pair(syntax, i, '(') == syntax_may_pair(moved, i, '('));
    }
}

static void type_at(Syntax *syntax, Buffer *text, size_t offset, const char *typed) {
    buffer_replace(text, offset, offset, typed, strlen(typed));
    syntax_update(syntax, text);
}

// More nodes than MANY_NODES in any code here.
enum { MUCH = 4 * MANY_NODES };

// What is typed right after a large deletion belongs to what is on both sides of it.
static void test_typing_at_gap(void) {
    enum { START = 17, REMOVED = 5 + 2 * MUCH };
    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, "/* a */ let b = `sssss${[]}sssss`;", 34);

    for (size_t i = 0; i < MUCH; i++) {
        buffer_replace(text, START + 8, START + 8, "1,", 2);
    }

    Buffer *before = buffer_copy(text);
    Syntax *syntax = syntax_open("a.js", text);
    finish_work();
    seconds_per_look = 1;
    buffer_replace(text, START + 5, START + 5 + REMOVED, "", 0);
    syntax_update(syntax, text);
    CHECK(syntax->newest && syntax->gap.new_end == syntax->gap.start);

    // Typing on doesn't stop the parse.
    size_t place = syntax->gap.start;
    type_at(syntax, text, place, "d");
    redraws = 0;
    finish_one();
    CHECK(redraws > 0);

    buffer_restore(text, before);
    syntax_update(syntax, text);
    finish_work();
    buffer_replace(text, START + 5, START + 5 + REMOVED, "", 0);
    syntax_update(syntax, text);
    place = syntax->gap.start;
    type_at(syntax, text, place, "d");
    CHECK(syntax->newest && syntax_kind_at(syntax, place) == KIND_STRING && !syntax_may_pair(syntax, place + 1, '('));
    CHECK(syntax_may_pair(syntax, buffer_length(text), '('));

    // Without its end it holds what is typed there, and without its beginning it doesn't.
    for (int i = 0; i < 2; i++) {
        size_t start = i ? 8 : START + 5;
        size_t end = i ? START + 5 + REMOVED : buffer_length(before);
        buffer_restore(text, before);
        syntax_update(syntax, text);
        finish_work();
        buffer_replace(text, start, end, "", 0);
        syntax_update(syntax, text);
        type_at(syntax, text, start, "''");
        CHECK(syntax->newest && syntax_kind_at(syntax, start) == (i ? KIND_TEXT : KIND_STRING));
        CHECK(syntax_kind_at(syntax, i ? start + 2 : start - 1) == KIND_STRING);
        CHECK(syntax_may_pair(syntax, start + 1, '(') == (i == 1));
    }

    finish_work();
    check_tree(syntax, text);
    syntax_close(syntax);
    buffer_free(before);
    buffer_free(text);
    finish_work();
    seconds_per_look = 0;
}

// A key typed over a large selection knows at once whether it is in a comment, as the tree is parsed around what is gone.
static void test_typing_over_much(void) {
    static const struct {
        const char *path;
        const char *before;
        const char *line;
        const char *after;
        Kind kind;
    } files[] = {
        {"a.c", "int a;\n// see ", "int b = 1;\n", "\nint c;\n", KIND_COMMENT},
        {"a.c", "int a;\n/* see ", "int b = 1;\n", " */\nint c;\n", KIND_COMMENT},
        {"a.py", "a = 1\n# see ", "b = 1\n", "\nc = 1\n", KIND_COMMENT},
        {"a.js", "let a = `see ", "let b = 1;\n", "`;\nlet c = 1;\n", KIND_STRING},
        {"a.html", "<script>\n// see ", "let b = 1;\n", "\n</script>\n", KIND_COMMENT},
    };

    int halfway = 0;

    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        size_t start = strlen(files[i].before);
        Buffer *text = buffer_new(NULL, 0);
        replace_all(text, files[i].before, start);

        while (buffer_length(text) < start + 3 * MUCH) {
            size_t end = buffer_length(text);
            buffer_replace(text, end, end, files[i].line, strlen(files[i].line));
        }

        size_t end = buffer_length(text);
        buffer_replace(text, end, end, files[i].after, strlen(files[i].after));
        Buffer *before = buffer_copy(text);
        Syntax *syntax = syntax_open(files[i].path, text);
        finish_work();
        draw(syntax, text);
        finish_work();
        buffer_replace(text, start, end, "x", 1);
        syntax_update(syntax, text);
        CHECK(!syntax->newest && !syntax->job);
        CHECK(syntax_kind_now(syntax, start) == files[i].kind && !syntax_may_pair(syntax, start + 1, '('));
        type_at(syntax, text, start + 1, "y");
        CHECK(syntax_kind_now(syntax, start + 1) == files[i].kind && !syntax_may_pair(syntax, start + 2, '('));
        finish_work();
        check_tree(syntax, text);
        buffer_restore(text, before);
        syntax_update(syntax, text);
        finish_work();

        // Even if there is only time for the first of the two parses.
        for (int looks = 1; looks < 80; looks += 1 + looks / 8) {
            seconds_per_look = 1.0 / 1024 / looks;
            buffer_replace(text, start, end, "x", 1);
            syntax_update(syntax, text);
            seconds_per_look = 0;

            if (!syntax->newest && syntax->job) {
                CHECK(syntax_kind_at(syntax, start) == files[i].kind);
                halfway++;
            }

            finish_work();
            check_tree(syntax, text);
            buffer_restore(text, before);
            syntax_update(syntax, text);
            finish_work();
        }

        buffer_free(before);
        syntax_close(syntax);
        buffer_free(text);
        finish_work();
    }

    CHECK(halfway > 0);
}

// Everything after a large deletion goes by where it is now.
static void test_after_gap(void) {
    static const struct {
        const char *path;
        const char *after;
        const char *place;
        char open;
        bool pairs;
    } files[] = {
        {"a.c", "\n// see\nint c;\n", "\nint c", '(', false},
        {"a.c", "\n/* see */\nint c;\n", "\nint c", '(', true},
        {"a.c", "\nint c = '';\n", "';\n", '(', false},
        {"a.js", "\nlet c = `see $ d`;\n", " d`", '{', true},
        {"a.js", "\nlet c = `see $ d`;\n", " d`", '(', false},
    };

    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        Buffer *text = buffer_new(NULL, 0);
        replace_all(text, files[i].after, strlen(files[i].after));

        while (buffer_length(text) < 5 * MUCH) {
            buffer_replace(text, 0, 0, "b = 1;\n", 7);
        }

        Syntax *syntax = syntax_open(files[i].path, text);
        finish_work();
        seconds_per_look = 1;
        buffer_replace(text, 7, 7 + 7 * (MUCH / 7), "", 0);
        syntax_update(syntax, text);
        char *bytes = flatten(text);
        size_t place = (size_t)(strstr(bytes, files[i].place) - bytes);
        CHECK(syntax->newest && syntax_may_pair(syntax, place, files[i].open) == files[i].pairs);

        // A small edit there leaves the gap as it is, and large ones make it reach over both.
        size_t end = syntax->gap.new_end;
        type_at(syntax, text, buffer_length(text), "\n");
        CHECK(syntax->newest && syntax->gap.new_end == end);
        buffer_replace(text, 0, MUCH + 1, "/", 1);
        syntax_update(syntax, text);
        CHECK(syntax->newest && syntax->gap.start == 0);
        end = buffer_length(text);
        char *much = calloc(1, MUCH + 1);
        memset(much, '\n', MUCH);
        type_at(syntax, text, buffer_length(text), much);
        CHECK(syntax->newest && syntax->gap.new_end > end);
        free(much);
        free(bytes);
        finish_work();
        check_tree(syntax, text);
        syntax_close(syntax);
        buffer_free(text);
        finish_work();
        seconds_per_look = 0;
    }

    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, "</script>\n", 10);

    for (int i = 0; i < 80; i++) {
        buffer_replace(text, 0, 0, i < 40 ? "let bc = 23;\n" : "const a = 1;\n", 13);

        if (i == 39) {
            buffer_replace(text, 0, 0, "</script>\n<script>\n", 19);
        }
    }

    buffer_replace(text, 0, 0, "<script>\n", 9);

    for (int i = 0; i < MUCH / 4; i++) {
        buffer_replace(text, 0, 0, "<p>a</p>\n", 9);
    }

    Syntax *syntax = syntax_open("a.html", text);
    finish_work();
    expect_kinds(syntax, text, "const", KIND_KEYWORD);
    expect_kinds(syntax, text, "let", KIND_KEYWORD);
    seconds_per_look = 1;
    buffer_replace(text, 9, 9 + 9 * (MUCH / 9), "", 0);
    syntax_update(syntax, text);
    CHECK(syntax->newest);
    expect_kinds(syntax, text, "const", KIND_KEYWORD);
    expect_kinds(syntax, text, "let", KIND_KEYWORD);
    finish_work();
    check_tree(syntax, text);

    // Each keeps its own tree when it moves to where the other was.
    for (int i = 0; i < 45; i++) {
        buffer_replace(text, 0, 0, "<p>ab</p>\n\n\n\n", 13);
    }

    syntax_update(syntax, text);
    expect_kinds(syntax, text, "1;", KIND_NUMBER);
    expect_kinds(syntax, text, "23", KIND_NUMBER);
    finish_work();
    check_tree(syntax, text);
    syntax_close(syntax);
    buffer_free(text);
    finish_work();
    seconds_per_look = 0;
}

static void test_broken_code_after_a_pause(void) {
    static const char code[] = "n n\n2\n2\na\na\n3a";
    const Language *language = language_for("a.js");
    TSParser *parser = ts_parser_new();
    CHECK(ts_parser_set_language(parser, language->grammar));
    TSTree *whole = ts_parser_parse_string(parser, NULL, code, sizeof code - 1);
    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, code, sizeof code - 1);
    Job job = {.parser = parser, .text = text, .deadline = platform_time()};
    run_job(&job);
    CHECK(!job.result && !job.cut_short);
    job.deadline = (double)INFINITY;
    run_job(&job);
    CHECK(job.result && same_nodes(ts_tree_root_node(job.result), ts_tree_root_node(whole)));
    ts_tree_delete(job.result);
    ts_tree_delete(whole);
    ts_parser_delete(parser);
    buffer_free(text);
}

static void test_yaml_below_unfinished_line(void) {
    static const char *const lines[] = {"b", "b:", "b: \"x", "b: 'x", "b: [", "b: {c"};

    for (size_t i = 0; i < sizeof lines / sizeof *lines; i++) {
        char code[32];
        size_t length = (size_t)snprintf(code, sizeof code, "a: 1\n%s\nc: 2\nd: 3", lines[i]);
        Buffer *text = buffer_new(NULL, 0);
        replace_all(text, code, length);
        Syntax *syntax = syntax_open("a.yaml", text);
        finish_work();
        CHECK(syntax_kind_now(syntax, length - 1) == KIND_NUMBER);
        syntax_close(syntax);
        buffer_free(text);
    }
}

static void test_long_yaml(void) {
    enum { BLANK_LINES = 40000 };
    static const char before[] = "a:\n- b: 1\n";
    static const char after[] = "  c: 2\n- b: 3";
    static char code[sizeof before + BLANK_LINES + sizeof after - 2];
    memset(code, '\n', sizeof code);
    memcpy(code, before, sizeof before - 1);
    memcpy(code + sizeof code - (sizeof after - 1), after, sizeof after - 1);
    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, code, sizeof code);
    Syntax *syntax = syntax_open("a.yaml", text);
    finish_work();
    CHECK(syntax_kind_now(syntax, sizeof code - 1) == KIND_NUMBER);
    syntax_close(syntax);
    buffer_free(text);
}

// The parser counts the bytes of the hole, but never gets any of them, nor what comes after it in their place.
static void test_text_with_hole(void) {
    enum { LENGTH = 300, START = 100, HOLE = 20 };
    char *bytes = malloc(LENGTH);

    for (size_t i = 0; i < LENGTH; i++) {
        bytes[i] = (char)i;
    }

    Buffer *text = buffer_new(bytes, LENGTH);
    Job job = {.text = text, .hole_start = START, .hole_end = START + HOLE, .deadline = (double)INFINITY};

    for (uint32_t offset = 0; offset < LENGTH + HOLE; offset = offset + 1 == START ? START + HOLE : offset + 1) {
        uint32_t length;
        const char *read = read_text(&job, offset, (TSPoint){0, 0}, &length);
        size_t place = offset < START ? offset : offset - HOLE;
        CHECK(length > 0 && memcmp(read, bytes + place, length) == 0 && (offset >= START || offset + length <= START));
    }

    buffer_free(text);
}

// The parse can stop anywhere, and what comes next may need the tree from before.
static void test_whole_file_replaced(void) {
    static const char *const paths[] = {"a.css", "a.html", "a.c", "a.md", "a.py", "a.yaml"};
    static const char *const lines[] = {"a { b: 1; }\n", "<p>a</p>\n", "int a;\n", "# a\n", "a = 1\n", "- a: 1\n"};

    for (size_t i = 0; i < sizeof paths / sizeof *paths; i++) {
        Buffer *text = buffer_new(NULL, 0);

        for (int j = 0; j < MUCH; j++) {
            buffer_replace(text, 0, 0, lines[i], strlen(lines[i]));
        }

        Syntax *syntax = syntax_open(paths[i], text);
        finish_work();
        Buffer *before = buffer_copy(text);

        for (int looks = 0; looks < 60; looks += 1 + looks / 8) {
            seconds_per_look = looks ? 1.0 / 1024 / looks : 1;
            buffer_replace(text, 0, buffer_length(text), "\n", 1);
            syntax_update(syntax, text);

            if (looks % 2) {
                finish_one();
            }

            buffer_restore(text, before);
            syntax_update(syntax, text);
            seconds_per_look = 0;
            finish_work();
            check_tree(syntax, text);
        }

        buffer_free(before);
        syntax_close(syntax);
        buffer_free(text);
        finish_work();
    }
}

// Of two colours that end up at the same place, the one inside stays on top.
static void test_cut_colours(void) {
    Buffer *text = buffer_new(NULL, 0);
    replace_all(text, "a `code` b\n", 11);

    for (int i = 0; i < MUCH; i++) {
        buffer_replace(text, 11, 11, "\n# b\n", 5);
    }

    Syntax *syntax = syntax_open("a.md", text);
    finish_work();
    draw(syntax, text);
    finish_work();
    Kind kind = syntax_kind_at(syntax, 2);
    seconds_per_look = 1;
    buffer_replace(text, 3, 11 + 5 * (MUCH - 10), "", 0);
    syntax_update(syntax, text);
    CHECK(syntax->newest && syntax_kind_at(syntax, 2) == kind);
    seconds_per_look = 0;
    syntax_close(syntax);
    buffer_free(text);
    finish_work();
}

static size_t add_starts(TSTreeCursor *cursor, uint32_t *starts, size_t count) {
    starts[count++] = ts_node_start_byte(ts_tree_cursor_current_node(cursor));

    if (ts_tree_cursor_goto_first_child(cursor)) {
        do {
            count = add_starts(cursor, starts, count);
        } while (ts_tree_cursor_goto_next_sibling(cursor));

        ts_tree_cursor_goto_parent(cursor);
    }

    return count;
}

// Some grammars hide tokens such as line breaks, where no node can be found.
static void test_counted_nodes(void) {
    glob_t samples = find_samples();

    for (size_t i = 0; i < samples.gl_pathc; i++) {
        Buffer *text = load(samples.gl_pathv[i]);
        Syntax *syntax = syntax_open(samples.gl_pathv[i], text);
        finish_work();
        TSNode root = ts_tree_root_node(syntax->tree);
        uint32_t *starts = malloc(ts_node_descendant_count(root) * sizeof *starts);
        TSTreeCursor cursor = ts_tree_cursor_new(root);
        size_t count = add_starts(&cursor, starts, 0);
        CHECK(count == ts_node_descendant_count(root));
        size_t first = 0;

        for (size_t start = 0; start <= buffer_length(text); start++) {
            while (first < count && starts[first] < start) {
                first++;
            }

            // Up to this node there are as many as are still few.
            size_t end = first + MANY_NODES < count ? starts[first + MANY_NODES] : buffer_length(text);
            CHECK(!removes_much(syntax->tree, (Change){start, end, start}));
            bool long_enough = end + 1 - start >= MANY_NODES / 4;
            CHECK(first + MANY_NODES >= count ||
                  removes_much(syntax->tree, (Change){start, end + 1, start}) == long_enough);
        }

        ts_tree_cursor_delete(&cursor);
        free(starts);
        syntax_close(syntax);
        buffer_free(text);
        finish_work();
    }

    globfree(&samples);
}

static void remove_much(Buffer *text, const TSTree *tree, uint64_t *random) {
    size_t length = buffer_length(text);
    Change change = {0};

    while (!removes_much(tree, change)) {
        change.start = random_number(random) % length;
        change.old_end = change.start + random_number(random) % (length / 2);
        change.old_end = change.old_end < length ? change.old_end : length;
    }

    buffer_replace(text, change.start, change.old_end, "", 0);
}

static void fuzz_gap(uint64_t seed) {
    static const char *const parts[] = {"x", " ", "\n", "1", "(", ")", "é", "\"", "/* a */", ""};
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 7;
    glob_t samples = find_samples();
    const char *path = samples.gl_pathv[random_number(&random) % samples.gl_pathc];
    Buffer *text = load(path);
    char *sample = flatten(text);
    size_t size = buffer_length(text);

    Syntax *syntax = syntax_open(path, text);
    finish_work();

    while (buffer_length(text) < 5000 || ts_node_descendant_count(ts_tree_root_node(syntax->tree)) < 5 * MANY_NODES) {
        buffer_replace(text, 0, 0, sample, size);
        syntax_update(syntax, text);
        finish_work();
    }

    Buffer *before = buffer_copy(text);
    size_t length = buffer_length(text);
    unsigned char *kinds = malloc(length);
    Syntax *moved = syntax_open(path, text);
    finish_work();
    draw(syntax, text);
    finish_work();
    remove_much(text, syntax->tree, &random);
    syntax_update(syntax, text);
    syntax_update(moved, text);
    CHECK(!syntax->newest && !syntax->job);
    finish_work();
    check_tree(syntax, text);
    buffer_restore(text, before);
    syntax_update(syntax, text);
    syntax_update(moved, text);
    finish_work();

    size_t count = find_matches(syntax, 0, length);
    bool has_code = false;

    for (size_t i = 0; i < count; i++) {
        has_code |= syntax->matches[i].kind == CODE;
    }

    for (size_t i = 0; i < length; i++) {
        kinds[i] = (unsigned char)syntax_kind_at(syntax, i);
    }

    seconds_per_look = 1;
    remove_much(text, syntax->tree, &random);
    syntax_update(syntax, text);
    move_by_hand(moved, text);
    CHECK(syntax->newest && syntax->job);

    for (size_t i = 0; i < buffer_length(text); i++) {
        bool typed = i >= syntax->gap.start && i < syntax->gap.new_end;
        size_t place = i < syntax->gap.start ? i : i + length - buffer_length(text);
        CHECK(typed || syntax_kind_at(syntax, i) == kinds[place]);
    }

    uint32_t way = random_number(&random) % 4;

    if (way == 0) {
        buffer_restore(text, before);
        syntax_update(syntax, text);
        CHECK(!syntax->newest);

        for (size_t i = 0; i < length; i++) {
            CHECK(syntax_kind_at(syntax, i) == kinds[i]);
        }
    }

    for (int i = 0; way > 0 && i < 12; i++) {
        const char *part = parts[random_number(&random) % (sizeof parts / sizeof *parts)];
        bool at_edge = random_number(&random) % 4 == 0;
        size_t offset = at_edge ? syntax->gap.new_end : random_number(&random) % (buffer_length(text) + 1);
        size_t rest = buffer_length(text) - offset;
        size_t removed = random_number(&random) % 4;
        buffer_replace(text, offset, offset + (removed < rest ? removed : rest), part, strlen(part));
        syntax_update(syntax, text);
        CHECK(syntax->newest);

        if (!has_code) {
            move_by_hand(moved, text);
            check_around_gap(syntax, moved, text);
        }
    }

    if (way == 2) {
        buffer_restore(text, before);
        syntax_update(syntax, text);
    } else if (way == 3) {
        size_t start = random_number(&random) % (buffer_length(text) / 2);
        buffer_replace(text, start, start + buffer_length(text) / 3, "", 0);
        syntax_update(syntax, text);
        finish_one();
        draw(syntax, text);
    }

    finish_work();
    check_tree(syntax, text);
    seconds_per_look = 0;
    syntax_close(syntax);
    syntax_close(moved);
    finish_work();
    buffer_free(before);
    buffer_free(text);
    free(kinds);
    free(sample);
    globfree(&samples);
}

// Paragraphs that are split, joined, moved, quoted and put back have the colours of a file that is opened like that.
static void fuzz_paragraphs(uint64_t seed) {
    static const char *const parts[] = {
        "Some *slanted* and **bold** text", "a `span` and [a link][name]", "[name]: https://example.com \"*Title*\"",
        "\n", "\n\n", "> ", "# ", "- ", "    ", "`", "**", "_", "![", "](b)", "é 漢 ", "<b>", "```html\n<i a=\"1\">\n```\n",
    };
    enum { PARTS = sizeof parts / sizeof *parts };
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 3;
    Buffer *text = buffer_new(NULL, 0);
    Buffer *versions[60];
    size_t count = 0;

    for (int i = 0; i < 60; i++) {
        const char *part = parts[random_number(&random) % (i % 2 ? 5 : PARTS)];
        buffer_replace(text, 0, 0, part, strlen(part));
    }

    Syntax *syntax = syntax_open("a.md", text);
    finish_work();

    while (count < 60) {
        seconds_per_look = random_number(&random) % 2 ? 0.0004 : 0;
        versions[count++] = buffer_copy(text);

        if (random_number(&random) % 4 == 0) {
            buffer_restore(text, versions[random_number(&random) % count]);
        } else {
            const char *part = random_number(&random) % 3 ? parts[random_number(&random) % PARTS] : "";
            size_t start = random_number(&random) % (buffer_length(text) + 1);
            size_t rest = buffer_length(text) - start;
            size_t removed = random_number(&random) % 3 ? 0 : random_number(&random) % 30;
            buffer_replace(text, start, start + (removed < rest ? removed : rest), part, strlen(part));
        }

        syntax_update(syntax, text);
        draw(syntax, text);

        if (random_number(&random) % 3 > 0) {
            continue;
        }

        seconds_per_look = 0;
        Syntax *fresh = syntax_open("a.md", text);
        finish_work();

        // Looking for the colours is what has some of the code parsed.
        for (int i = 0; i < DEPTH_LIMIT; i++) {
            draw(syntax, text);
            draw(fresh, text);
            finish_work();
        }

        // A long one is parsed again after each edit, and Markdown can be read in more than one way.
        for (size_t i = 0, part = 0; i < buffer_length(text); i++) {
            while (part < fresh->part_count && i >= fresh->parts[part].end) {
                part++;
            }

            bool in_part = part < fresh->part_count && i >= fresh->parts[part].start;
            CHECK(in_part || syntax_kind_at(syntax, i) == syntax_kind_at(fresh, i));
        }

        syntax_close(fresh);
    }

    seconds_per_look = 0;
    syntax_close(syntax);
    finish_work();
    buffer_free(text);

    while (count > 0) {
        buffer_free(versions[--count]);
    }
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

static void test_too_big(bool most_parts) {
    static char big[SYNTAX_LIMIT + 1];

    for (size_t i = 0; i < sizeof big; i++) {
        static const char part[] = "int a; /* The time goes up with the number of parts, and not with the size. */ ";
        big[i] = most_parts ? ';' : part[i % (sizeof part - 1)];
    }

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

    // What replaces much of it can be longer.
    replace_all(text, big, sizeof big - 1);
    syntax_update(syntax, text);
    finish_work();
    buffer_replace(text, 0, sizeof big / 2, big, sizeof big / 2 + 1);
    buffer_replace(text, 0, 1, " ", 1);
    syntax_update(syntax, text);
    CHECK(!syntax->tree && !syntax->job);
    replace_all(text, "int a;", 6);
    syntax_update(syntax, text);
    check_tree(syntax, text);
    syntax_close(syntax);
    buffer_free(text);
}

static void close_in_background(void *syntax) {
    syntax_close(syntax);
}

static void close_elsewhere(Syntax *syntax) {
    syntax_let_go(syntax);
    CHECK(!syntax->text && !syntax->newest && !syntax->parsed);
    platform_background(close_in_background, nothing_to_do, syntax);
}

static void test_close_while_parsing(void) {
    seconds_per_look = 1;

    for (int i = 0; i < 20; i++) {
        Buffer *text = load("src/app.c");
        Syntax *syntax = syntax_open("a.c", text);
        CHECK(syntax->job && !syntax->tree);
        buffer_replace(text, 0, 0, "x", 1);
        syntax_update(syntax, text);

        if (i % 2) {
            syntax_close(syntax);
        } else {
            close_elsewhere(syntax);
        }

        buffer_free(text);
    }

    Buffer *text = load("src/app.c");
    seconds_per_look = 0;
    Syntax *syntax = syntax_open("a.c", text);
    finish_work();
    seconds_per_look = 1;
    uint64_t random = 1;
    remove_much(text, syntax->tree, &random);
    syntax_update(syntax, text);
    CHECK(syntax->newest && syntax->job);
    close_elsewhere(syntax);
    buffer_free(text);
    finish_work();
    seconds_per_look = 0;
}

static void fuzz(uint64_t seed) {
    static const char *const sources[] = {"src/app.c", "src/editor/text/undo.c", "src/view/layout.c", "src/platform/platform.h"};
    static const char *const parts[] = {
        "x", "(", ")", "{", "}", "\"", "'", ";", "\n", "\r\n", "/*", "*/", "// ", "\\", "#if A\n", "\n#endif\n",
        "return 1;", "int f(void) {\n    g();\n}\n", " ", "é", "è", "漢", "\xFF", "\xC3", "\xA9", "->a", ", b", "\t",
        "r#\"", "\"#", "/// a\n", "'a", "`", "${", "</", "=>",
        "<script>", "</script>", "<style>", "\n```js\n", "\n```\n", "\n> ",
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

        // check_tree has every part parsed before it draws, so this also draws without it.
        if (random_number(&random) % 2 == 0) {
            draw(syntax, text);
        }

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

    close_elsewhere(syntax);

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
    threaded = true;
    test_prepared_ahead();
    threaded = false;
    test_languages();
    test_split_characters();

    for_each_language("colours", test_kinds);
    for_each_language("inside a string or comment", test_strings_and_comments);
    test_kept_blocks();
    test_short_line_between_long();
    test_edits_during_a_parse();
    test_undo_of_one_unparsed_edit();
    test_undo_held_down();
    test_parse_reaches_limit();
    test_limit_at_gap();
    test_typing_at_gap();
    test_typing_over_much();
    test_after_gap();
    test_yaml_below_unfinished_line();
    test_long_yaml();
    test_text_with_hole();
    test_broken_code_after_a_pause();
    test_counted_nodes();
    test_whole_file_replaced();
    test_cut_colours();

    for (int i = 0; i < 2; i++) {
        threaded = i;
        // This is slow with as many parts as fit, so only the process with the first seeds does that.
        test_too_big(first == 0);
        test_close_while_parsing();
        test_redraws_when_ready();
        test_long_code();
        test_typing_in_long_code();
        test_deep_code();
        test_edit_in_short_code();
        test_short_code_kept();
        test_short_code_forgotten();
        test_short_code_of_files();
        test_short_code_beside_other();
        test_colours_stay();
        test_typing_in_short_code();

        if (!threaded) {
            test_short_code_in_long();
        }
        test_same_short_code();
        test_huge_comment();
    }

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        threaded = seed % 2;
        fuzz(seed);
        fuzz_gap(seed);
        fuzz_paragraphs(seed);
    }

    CHECK(background_count > 0 && valid_count > 0 && part_count > 0);
    printf("syntax: passed, seeds %llu to %llu (%d valid versions, %d parses in the background)\n",
           (unsigned long long)first, (unsigned long long)(first + rounds - 1), valid_count, background_count);
}
