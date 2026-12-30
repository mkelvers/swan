#include "test.h"

#include "editor/find.h"
#include "editor/keymap.h"
#include "editor/lines.h"
#include "editor/pairs.h"
#include "editor/text/pieces.h"
#include "editor/text/unicode.h"
#include "fake_platform.h"

#include <libproc.h>
#include <unistd.h>

static void set(Editor *editor, const char *state) {
    char *bytes = malloc(strlen(state) + 1);
    size_t length = 0;
    size_t anchor = SIZE_MAX;
    size_t head = 0;

    for (const char *c = state; *c; c++) {
        if (*c == '|') {
            head = length;
        } else if (*c == '^') {
            anchor = length;
        } else {
            bytes[length++] = *c;
        }
    }

    editor_open(editor, bytes, length);
    editor_select(editor, anchor == SIZE_MAX ? head : anchor, head);
}

static void expect(const Editor *editor, const char *state) {
    char actual[4096];
    size_t length = 0;
    const Selection *selection = &editor->selections[0];

    for (size_t i = 0; i <= buffer_length(editor->buffer); i++) {
        if (i == selection->anchor && selection->anchor != selection->head) {
            actual[length++] = '^';
        }

        if (i == selection->head) {
            actual[length++] = '|';
        }

        length += buffer_read(editor->buffer, i, 1, actual + length);
    }

    actual[length] = 0;

    if (strcmp(actual, state) != 0) {
        fprintf(stderr, "expected: %s\n  actual: %s\n", state, actual);
        abort();
    }
}

typedef struct {
    const char *before;
    Command command;
    bool extend;
    const char *after;
} Case;

static const Case cases[] = {
    {"ab|c", COMMAND_LEFT, false, "a|bc"},
    {"a|bc", COMMAND_RIGHT, true, "a^b|c"},
    {"^abc|", COMMAND_LEFT, false, "|abc"},
    {"|abc^", COMMAND_RIGHT, false, "abc|"},
    {"one two|", COMMAND_WORD_LEFT, false, "one |two"},
    {"one| two", COMMAND_WORD_RIGHT, false, "one two|"},
    {"    ab|c", COMMAND_LINE_START, false, "    |abc"},
    {"    |abc", COMMAND_LINE_START, false, "|    abc"},
    {"|    abc", COMMAND_LINE_START, false, "    |abc"},
    {"a|b\ncd", COMMAND_LINE_END, false, "ab|\ncd"},
    {"a|b\r\ncd", COMMAND_LINE_END, false, "ab|\r\ncd"},
    {"abc|\nd", COMMAND_DOWN, false, "abc\nd|"},
    {"ab|c", COMMAND_UP, false, "|abc"},
    {"ab|c", COMMAND_DOWN, false, "abc|"},
    {"a\nb|\nc", COMMAND_DOCUMENT_START, true, "|a\nb^\nc"},

    {"ab|c", COMMAND_DELETE_LEFT, false, "a|c"},
    {"a^b|c", COMMAND_DELETE_LEFT, false, "a|c"},
    {"ab|c", COMMAND_DELETE_RIGHT, false, "ab|"},
    {"|", COMMAND_DELETE_LEFT, false, "|"},
    {"é👩‍👩‍👧|", COMMAND_DELETE_LEFT, false, "é|"},
    {"    x\n        |y", COMMAND_DELETE_LEFT, false, "    x\n    |y"},
    {"    x\n      |y", COMMAND_DELETE_LEFT, false, "    x\n    |y"},
    {"a  |b", COMMAND_DELETE_LEFT, false, "a |b"},
    {"one two|", COMMAND_DELETE_WORD_LEFT, false, "one |"},
    {"on|e\ntwo", COMMAND_DELETE_LINE_LEFT, false, "|e\ntwo"},
    {"on|e\ntwo", COMMAND_DELETE_LINE_RIGHT, false, "on|\ntwo"},
    {"one|\ntwo", COMMAND_DELETE_LINE_RIGHT, false, "one|two"},
    {"a\nb|b\nc", COMMAND_DELETE_LINE, false, "a\n|c"},
    {"a\nb|b", COMMAND_DELETE_LINE, false, "|a"},
    {"a|", COMMAND_DELETE_LINE, false, "|"},

    {"  a|b", COMMAND_NEWLINE, false, "  a\n  |b"},
    {"  a\n  if {|", COMMAND_NEWLINE, false, "  a\n  if {\n    |"},
    {"\ta(|", COMMAND_NEWLINE, false, "\ta(\n\t\t|"},
    {"  if {|}", COMMAND_NEWLINE, false, "  if {\n    |\n  }"},
    {"\tx\r\n\t[^a|]b", COMMAND_NEWLINE, false, "\tx\r\n\t[\r\n\t\t|\r\n\t]b"},
    {"(|}", COMMAND_NEWLINE, false, "(\n    |}"},
    {"a\r\n|b", COMMAND_NEWLINE, false, "a\r\n\r\n|b"},
    {"  a|b\nc", COMMAND_LINE_BELOW, false, "  ab\n  |\nc"},
    {"  a|b\nc", COMMAND_LINE_ABOVE, false, "  |\n  ab\nc"},

    {"a|b", COMMAND_TAB, false, "a   |b"},
    {"\tx\na|b", COMMAND_TAB, false, "\tx\na\t|b"},
    {"^a\n\nb|", COMMAND_TAB, false, "^    a\n\n    b|"},
    {"^a\nb\n|c", COMMAND_INDENT, false, "^    a\n    b\n|c"},
    {"    a\n  ^b\n\tc|", COMMAND_OUTDENT, false, "    a\n^b\nc|"},
    {"a|", COMMAND_OUTDENT, false, "a|"},

    {"a\nb|b\nc", COMMAND_MOVE_LINE_UP, false, "b|b\na\nc"},
    {"a\nb|b\nc", COMMAND_MOVE_LINE_DOWN, false, "a\nc\nb|b"},
    {"^a\nb|\nc", COMMAND_MOVE_LINE_DOWN, false, "c\n^a\nb|"},
    {"a|\nb", COMMAND_MOVE_LINE_UP, false, "a|\nb"},
    {"a|\nb", COMMAND_COPY_LINE_DOWN, false, "a\na|\nb"},
    {"a|\nb", COMMAND_COPY_LINE_UP, false, "a|\na\nb"},
    {"a\nb|b\nc", COMMAND_SELECT_LINE, false, "a\n^bb\n|c"},
    {"a|b", COMMAND_SELECT_ALL, false, "^ab|"},
};

static void test_commands(void) {
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        Editor editor;
        set(&editor, cases[i].before);
        editor_run(&editor, cases[i].command, cases[i].extend, 10);
        expect(&editor, cases[i].after);
        editor_close(&editor);
    }
}

static void type(Editor *editor, const char *text) {
    for (; *text; text++) {
        pairs_type(editor, text, 1, true);
    }
}

typedef struct {
    const char *before;
    const char *typed;
    const char *after;
} TypeCase;

static const TypeCase type_cases[] = {
    {"|", "(", "(|)"},
    {"|", "[{", "[{|}]"},
    {"|", "\"", "\"|\""},
    {"a |;", "`", "a `|`;"},
    {"|\r\nb", "'", "'|'\r\nb"},

    // Only where nothing is about to be enclosed by mistake.
    {"|a", "(", "(|a"},
    {"|漢", "(", "(|漢"},
    {"|(a)", "(", "(|(a)"},
    {"|\"a\"", "(", "(|)\"a\""},
    {"|\"a\"", "'", "'|\"a\""},
    {"don|", "'t", "don't|"},
    {"é|", "\"", "é\"|"},
    {"f|", "(", "f(|)"},

    // Stepping over what was added, and nothing else.
    {"|", "f(a)", "f(a)|"},
    {"|", "([{}])", "([{}])|"},
    {"|", "\"a b\";", "\"a b\";|"},
    {"|", "()))", "()))|"},
    {"(|)", ")", "()|)"},
    {"\"|\"", "\"", "\"\"|\""},
    {"|", "\"\\\"", "\"\\\"|\""},
    {"|", "(]", "(]|)"},

    // Selected text is wrapped and stays selected.
    {"a ^b c| d", "(", "a (^b c|) d"},
    {"a |b\nc^ d", "{", "a {|b\nc^} d"},
    {"^a|", "\"'", "\"'^a|'\""},
    {"^a|", ")", ")|"},
    {"a^ \n\t|b", "(", "a(|b"},
    {"^\"|a", "'", "'|a"},
    {"^\"|a", "(", "(^\"|)a"},
};

static void test_pairs(void) {
    for (size_t i = 0; i < sizeof type_cases / sizeof *type_cases; i++) {
        Editor editor;
        set(&editor, type_cases[i].before);
        type(&editor, type_cases[i].typed);
        expect(&editor, type_cases[i].after);
        editor_close(&editor);
    }
}

static void test_pair_tracking(void) {
    Editor editor;

    // Moving inside the pair keeps it, and leaving forgets it.
    set(&editor, "x|");
    type(&editor, "(ab");
    editor_run(&editor, COMMAND_LEFT, false, 1);
    editor_run(&editor, COMMAND_RIGHT, false, 1);
    type(&editor, ")");
    expect(&editor, "x(ab)|");
    type(&editor, "(");
    editor_run(&editor, COMMAND_RIGHT, false, 1);
    editor_run(&editor, COMMAND_LEFT, false, 1);
    type(&editor, ")");
    expect(&editor, "x(ab)()|)");
    editor_close(&editor);

    // A line break or a change around the pair ends it too.
    set(&editor, "|");
    type(&editor, "(");
    editor_run(&editor, COMMAND_NEWLINE, false, 1);
    editor_run(&editor, COMMAND_DELETE_RIGHT, false, 1);
    type(&editor, ")");
    expect(&editor, "(\n    )|)");
    editor_close(&editor);

    // Pasted text is left as it is.
    set(&editor, "|");
    platform_copy("(", 1);
    editor_run(&editor, COMMAND_PASTE, false, 1);
    expect(&editor, "(|");
    editor_close(&editor);
}

static void test_pair_deletion(void) {
    Editor editor;
    set(&editor, "a|");
    type(&editor, "([");
    editor_run(&editor, COMMAND_DELETE_LEFT, false, 1);
    expect(&editor, "a(|)");
    editor_run(&editor, COMMAND_DELETE_WORD_LEFT, false, 1);
    expect(&editor, "a|");
    type(&editor, "(b");
    editor_run(&editor, COMMAND_DELETE_LEFT, false, 1);
    editor_run(&editor, COMMAND_DELETE_LEFT, false, 1);
    expect(&editor, "a|");
    editor_undo(&editor);
    expect(&editor, "a(b|)");
    editor_close(&editor);

    // A pair the user typed out themselves loses only one side.
    set(&editor, "(|)");
    editor_run(&editor, COMMAND_DELETE_LEFT, false, 1);
    expect(&editor, "|)");
    editor_close(&editor);
}

static void test_pair_undo(void) {
    Editor editor;
    set(&editor, "|");
    type(&editor, "foo(bar);");
    expect(&editor, "foo(bar);|");
    editor_undo(&editor);
    expect(&editor, "foo|");
    editor_undo(&editor);
    expect(&editor, "|");
    editor_redo(&editor);
    editor_redo(&editor);
    expect(&editor, "foo(bar);|");
    editor_close(&editor);

    set(&editor, "a ^b| c");
    type(&editor, "([");
    expect(&editor, "a ([^b|]) c");
    editor_undo(&editor);
    expect(&editor, "a (^b|) c");
    type(&editor, "x");
    editor_undo(&editor);
    expect(&editor, "a (^b|) c");
    editor_undo(&editor);
    expect(&editor, "a ^b| c");
    editor_close(&editor);

    // The closing bracket is still known after undoing part of what is inside.
    set(&editor, "|");
    type(&editor, "(one two");
    editor_undo(&editor);
    expect(&editor, "(one |)");
    editor_redo(&editor);
    expect(&editor, "(one two|)");
    editor_undo(&editor);
    type(&editor, ")");
    expect(&editor, "(one )|");
    editor_close(&editor);

    // Undoing the pair forgets it, so the bracket already there isn't skipped.
    set(&editor, "|)");
    type(&editor, "(");
    expect(&editor, "(|))");
    editor_undo(&editor);
    type(&editor, ")");
    expect(&editor, ")|)");
    editor_close(&editor);
}

static void test_undo(void) {
    Editor editor;
    set(&editor, "|");
    uint64_t empty = editor.revision;
    type(&editor, "one two");
    expect(&editor, "one two|");
    editor_undo(&editor);
    expect(&editor, "one |");
    editor_undo(&editor);
    expect(&editor, "|");
    CHECK(editor.revision == empty);
    editor_undo(&editor);
    expect(&editor, "|");
    editor_redo(&editor);
    editor_redo(&editor);
    expect(&editor, "one two|");
    editor_undo(&editor);
    type(&editor, "x");
    editor_redo(&editor);
    expect(&editor, "one x|");
    editor_close(&editor);
}

static void test_goal_column(void) {
    Editor editor;
    set(&editor, "abcdef|\na\nabcdef");
    editor_run(&editor, COMMAND_DOWN, false, 1);
    expect(&editor, "abcdef\na|\nabcdef");
    editor_run(&editor, COMMAND_DOWN, false, 1);
    expect(&editor, "abcdef\na\nabcdef|");
    editor_close(&editor);
}

static void test_clipboard(void) {
    Editor editor;
    set(&editor, "one\ntw|o\nthree");
    editor_run(&editor, COMMAND_COPY, false, 1);
    CHECK(strcmp(fake.clipboard, "two\n") == 0);
    editor_run(&editor, COMMAND_PASTE, false, 1);
    expect(&editor, "one\ntwo\ntw|o\nthree");
    editor_run(&editor, COMMAND_CUT, false, 1);
    expect(&editor, "one\ntwo\n|three");
    editor_close(&editor);

    set(&editor, "a\r\n|");
    platform_copy("x\ny\r\nz", 6);
    editor_run(&editor, COMMAND_PASTE, false, 1);
    expect(&editor, "a\r\nx\r\ny\r\nz|");
    editor_close(&editor);

    // So does a whole line, as often as it is pasted.
    set(&editor, "li|ne\r\n");
    editor_run(&editor, COMMAND_COPY, false, 1);
    CHECK(strcmp(fake.clipboard, "line\r\n") == 0);
    editor_close(&editor);
    set(&editor, "a\nb|c\n");
    editor_run(&editor, COMMAND_PASTE, false, 1);
    expect(&editor, "a\nline\nb|c\n");
    editor_run(&editor, COMMAND_PASTE, false, 1);
    expect(&editor, "a\nline\nline\nb|c\n");
    editor_undo(&editor);
    editor_undo(&editor);
    expect(&editor, "a\nb|c\n");
    editor_run(&editor, COMMAND_COPY, false, 1);
    editor_close(&editor);
    set(&editor, "a\r\nd|e\r\n");
    editor_run(&editor, COMMAND_PASTE, false, 1);
    expect(&editor, "a\r\nbc\r\nd|e\r\n");
    editor_close(&editor);
}

static void test_find(void) {
    static const char text[] = "Foo foo\nÅNGSTRÖM ångström\nfoo";
    char *bytes = malloc(sizeof text);
    memcpy(bytes, text, sizeof text);
    Buffer *buffer = buffer_new(bytes, sizeof text - 1);
    size_t end = buffer_length(buffer);
    Match match;
    CHECK(find_first(buffer, "FOO", 3, 0, end, &match) && match.start == 0 && match.end == 3);
    CHECK(find_first(buffer, "foo", 3, 1, end, &match) && match.start == 4);
    CHECK(find_last(buffer, "foo", 3, 0, end, &match) && match.start == end - 3);
    CHECK(find_last(buffer, "foo", 3, 0, end - 3, &match) && match.start == 4);
    CHECK(find_first(buffer, "ångström", strlen("ångström"), 0, end, &match) && match.start == 8);
    CHECK(!find_first(buffer, "missing", 7, 0, end, &match));
    CHECK(!find_first(buffer, "", 0, 0, end, &match));
    CHECK(!find_first(buffer, "foo?", 4, 0, end, &match));
    buffer_free(buffer);
}

static Buffer *buffer_of(const char *text, size_t length) {
    char *bytes = malloc(length + 1);
    memcpy(bytes, text, length);

    return buffer_new(bytes, length);
}

static void test_find_other_forms(void) {
    static const char text[] = "a \u212Aelvin \u017Fkin";
    Buffer *buffer = buffer_of(text, sizeof text - 1);
    size_t end = buffer_length(buffer);
    Match match;
    CHECK(find_first(buffer, "kelvin", 6, 0, end, &match) && match.start == 2 && match.end == 10);
    CHECK(find_first(buffer, "SKIN", 4, 0, end, &match) && match.start == 11 && match.end == end);
    CHECK(find_last(buffer, "k", 1, 0, 11, &match) && match.start == 2);
    buffer_free(buffer);

    // Every letter outside ASCII that has an ASCII form.
    for (uint32_t point = 0x80; point < 0x10000; point++) {
        char letter = (char)unicode_fold(point);

        if (unicode_fold(point) >= 0x80) {
            continue;
        }

        char bytes[] = {(char)(0xE0 | point >> 12), (char)(0x80 | (point >> 6 & 0x3F)), (char)(0x80 | (point & 0x3F))};
        size_t size = 3;

        if (point < 0x800) {
            bytes[0] = (char)(0xC0 | point >> 6);
            bytes[1] = bytes[2];
            size = 2;
        }

        buffer = buffer_of(bytes, size);
        CHECK(find_first(buffer, &letter, 1, 0, size, &match) && match.start == 0 && match.end == size);
        buffer_free(buffer);
    }
}

// The search skips blocks of 32 bytes, so a letter outside ASCII can be in the block after the start of its match.
static void test_find_across_blocks(void) {
    enum { OFFSETS = 66, LONGEST = 70 };

    for (size_t length = 2; length <= LONGEST; length++) {
        for (size_t start = 0; start < OFFSETS; start++) {
            size_t place = 1 + start % (length - 1);
            char query[LONGEST];
            char text[256];
            memset(query, 'a', length);
            query[place] = 'k';
            memset(text, '.', sizeof text);
            memset(text + start, 'a', length + 2);
            memcpy(text + start + place, "\u212A", 3);
            Buffer *buffer = buffer_of(text, sizeof text);
            Match match;
            CHECK(find_first(buffer, query, length, 0, sizeof text, &match));
            CHECK(match.start == start && match.end == start + length + 2);
            buffer_free(buffer);
        }
    }
}

static bool model_match(const char *text, size_t length, size_t start, const char *query, size_t query_length, Match *match) {
    size_t offset = start;

    if (((unsigned char)text[start] & 0xC0) == 0x80) {
        return false;
    }

    for (size_t position = 0; position < query_length;) {
        size_t text_size;
        size_t query_size;

        if (offset == length || unicode_fold(unicode_decode(text + offset, length - offset, &text_size)) !=
                                    unicode_fold(unicode_decode(query + position, query_length - position, &query_size))) {
            return false;
        }

        offset += text_size;
        position += query_size;
    }

    *match = (Match){start, offset};

    return true;
}

static size_t random_text(uint64_t *random, size_t parts, char *out) {
    static const char *const ascii[] = {"a", "A", "k", "S", " ", "  ", "\n", "@", "`", "return", "0"};
    static const char *const others[] = {"\u212A", "\u017F", "\u00E9", "\u00C9", "\u4E2D", "\U0001F44D", "\xFF", "\xC3", "\x80", "\uFFFD"};
    // Long runs of ASCII and text without it take different ways through the search.
    uint32_t rarity = (uint32_t[]){1, 4, 100, UINT32_MAX}[random_number(random) % 4];
    size_t length = 0;

    for (size_t i = 0; i < parts; i++) {
        bool other = random_number(random) % rarity == 0;
        const char *part = other ? others[random_number(random) % 10] : ascii[random_number(random) % 11];
        memcpy(out + length, part, strlen(part));
        length += strlen(part);
    }

    return length;
}

static void fuzz_find(uint64_t seed) {
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 7;
    char text[4096];
    size_t length = random_text(&random, random_number(&random) % 300, text);

    // Text made of its own beginning nearly matches in many places.
    bool repeats = length > 0 && random_number(&random) % 2;

    if (repeats) {
        length = random_text(&random, 1 + random_number(&random) % 2, text);

        for (size_t size; length < 1500; length += size) {
            size = 1 + random_number(&random) % length;
            memcpy(text + length, text, size);
        }

        // Both are read as the same character, but no match begins with the second one.
        for (size_t i = 0; i < length; i++) {
            text[i] = text[i] == '\xFF' && random_number(&random) % 8 == 0 ? '\x80' : text[i];
        }
    }

    Buffer *buffer = buffer_of(text, length);

    for (int i = random_number(&random) % 20; i > 0; i--) {
        size_t at = random_number(&random) % (length + 1);
        char added[64];
        size_t size = random_text(&random, 3, added);
        buffer_replace(buffer, at, at, added, size);
        length += size;
    }

    buffer_read(buffer, 0, length, text);

    for (int i = 0; i < 30; i++) {
        char query[256];
        size_t query_length = random_text(&random, 1 + random_number(&random) % 3, query);

        // Text that is really there, in the other case.
        if (i % 2 == 0 && length > 0) {
            size_t start = random_number(&random) % length;
            size_t longest = length - start < 100 ? length - start : 100;
            query_length = repeats ? longest : 1 + random_number(&random) % longest;

            for (size_t j = 0; j < query_length; j++) {
                char byte = text[start + j];
                bool letter = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z');
                query[j] = letter ? byte ^ 0x20 : byte;
            }
        }

        size_t from = random_number(&random) % (length + 1);
        size_t limit = from + random_number(&random) % (length - from + 1);
        size_t matches = 0;
        Match match;
        Match first = {0};
        Match last = {0};

        for (size_t start = from; start < limit; start++) {
            if (model_match(text, length, start, query, query_length, &last)) {
                first = matches++ == 0 ? last : first;
            }
        }

        CHECK(find_first(buffer, query, query_length, from, limit, &match) == (matches > 0));
        CHECK(matches == 0 || (match.start == first.start && match.end == first.end));
        CHECK(find_last(buffer, query, query_length, from, limit, &match) == (matches > 0));
        CHECK(matches == 0 || (match.start == last.start && match.end == last.end));
    }

    buffer_free(buffer);
}

// The first bytes that look like the query begin inside a character, and overlap a real match.
static void test_find_in_damaged_text(void) {
    enum { BEFORE = 20 };
    char text[BEFORE + 5 * 11];
    memset(text, '\xFF', sizeof text);
    text[BEFORE] = '\x80';

    for (size_t end = BEFORE + 10; end < sizeof text; end += 11) {
        text[end] = 'b';
    }

    Buffer *buffer = buffer_of(text, sizeof text);
    Match match;
    CHECK(find_first(buffer, text + BEFORE + 11, 44, 0, sizeof text, &match));
    CHECK(match.start == BEFORE + 11 && match.end == sizeof text);
    buffer_free(buffer);
}

// Unlike time, this doesn't depend on what else the computer does.
static uint64_t instructions(void) {
    struct rusage_info_v4 usage;
    CHECK(proc_pid_rusage(getpid(), RUSAGE_INFO_V4, (rusage_info_t *)&usage) == 0);

    return usage.ri_instructions;
}

// The search changes its way in between, and may not lose a match that begins just there.
static void test_find_at_end_of_run(void) {
    enum { LONGEST = 4000, BEFORE = 40 };
    char query[BEFORE + 1];
    memset(query, 'a', BEFORE);
    query[BEFORE] = 'b';
    char *text = malloc(LONGEST + 1);
    memset(text, 'a', LONGEST);
    text[LONGEST] = 'b';
    Buffer *buffer = buffer_new(text, LONGEST + 1);

    for (size_t from = 0; from <= LONGEST - BEFORE; from++) {
        Match match;
        CHECK(find_first(buffer, query, sizeof query, from, LONGEST, &match) && match.start == LONGEST - BEFORE);
    }

    buffer_free(buffer);
}

// However often a query nearly matches, a search reads the text only a few times.
static void test_work_in_repeating_text(void) {
    enum { LENGTH = 60000, RUN = 5000, MOST = 5 };
    static const struct {
        const char *part;
        size_t before;
        const char *middle;
        size_t after;
    } searches[] = {{"a", 40, "b", 0}, {"a", 16, "b", 16}, {"a", 300, "b", 0}, {"0,", 12, "1,", 3},
                    {"0000,", 40, "1", 0}, {"\u4E00", 20, "b", 0}};
    char query[400];

    for (size_t i = 0; i < sizeof searches / sizeof *searches; i++) {
        size_t size = strlen(searches[i].part);
        char *text = malloc(LENGTH);
        size_t length = 0;

        for (size_t j = 0; j < LENGTH; j += size) {
            memcpy(text + j, searches[i].part, size);
        }

        for (size_t j = 0; j <= searches[i].before + searches[i].after; j++) {
            const char *part = j == searches[i].before ? searches[i].middle : searches[i].part;
            memcpy(query + length, part, strlen(part));
            length += strlen(part);
        }

        Buffer *buffer = buffer_new(text, LENGTH);
        Match match;
        uint64_t begin = instructions();

        for (size_t offset = 0, step; offset < LENGTH; offset += step) {
            char bytes[4];
            unicode_decode(bytes, buffer_read(buffer, offset, sizeof bytes, bytes), &step);
        }

        uint64_t once = instructions() - begin;
        begin = instructions();
        CHECK(!find_first(buffer, query, length, 0, LENGTH, &match));
        CHECK(instructions() - begin < once * MOST);
        begin = instructions();
        CHECK(find_last(buffer, text, RUN * size, 0, LENGTH, &match) && match.start == LENGTH - RUN * size);
        CHECK(instructions() - begin < once * MOST * 5);
        buffer_free(buffer);
    }
}

static void test_command_names(void) {
    for (int i = COMMAND_NONE + 1; i < COMMAND_COUNT; i++) {
        const char *name = command_name((Command)i);

        if (!name) {
            fprintf(stderr, "command %d has no name in commands.c\n", i);
        }

        CHECK(name && strstr(name, ": "));
    }

    // Two with the same name would both be found as the first.
    for (int i = COMMAND_NONE + 1; i < COMMAND_COUNT; i++) {
        CHECK(command_named(command_name((Command)i)) == (Command)i);
    }

    CHECK(command_named("edit: nothing") == COMMAND_NONE);
}

static void test_keymap(void) {
    bool extend;
    CHECK(keymap_command(KEY_LEFT, MODIFIER_SHIFT | MODIFIER_OPTION, &extend) == COMMAND_WORD_LEFT && extend);
    CHECK(keymap_command('z', MODIFIER_COMMAND | MODIFIER_SHIFT, &extend) == COMMAND_REDO && !extend);
    CHECK(keymap_command('c', MODIFIER_COMMAND | MODIFIER_SHIFT, &extend) == COMMAND_NONE);
    CHECK(keymap_command('a', 0, &extend) == COMMAND_NONE);
}

static bool shows_shortcut(Command command, uint32_t wanted, unsigned wanted_modifiers) {
    uint32_t key;
    unsigned modifiers;

    return keymap_shortcut(command, &key, &modifiers) && key == wanted && modifiers == wanted_modifiers;
}

static bool complains(const char *text, const char *wanted) {
    char problem[ERROR_LIMIT] = "";
    bool right = keymap_read(text, strlen(text), problem);

    if (strcmp(problem, wanted) != 0) {
        fprintf(stderr, "said: %s\n", problem);
        return false;
    }

    return !right;
}

static void test_reading_keys(void) {
    char problem[ERROR_LIMIT];
    size_t length;
    char *keys = read_file("build/keys/mac.toml", &length);

    if (!keymap_read(keys, length, problem)) {
        fprintf(stderr, "keys/mac.toml: %s\n", problem);
        CHECK(false);
    }

    for (int i = COMMAND_NONE + 1; i < COMMAND_COUNT; i++) {
        uint32_t key;
        unsigned modifiers;
        CHECK(keymap_shortcut((Command)i, &key, &modifiers));
    }

    CHECK(shows_shortcut(COMMAND_ZOOM_IN, '=', MODIFIER_COMMAND));
    CHECK(shows_shortcut(COMMAND_SAVE_AS, 's', MODIFIER_COMMAND | MODIFIER_SHIFT));

    // The first one in a list is what the menus show.
    static const char several[] = "[edit]\nredo = ['shift+cmd++', 'a']\nundo = 'f8'\nnew_line = []\n";
    CHECK(keymap_read(several, strlen(several), problem));
    bool extend;
    CHECK(keymap_command('+', MODIFIER_COMMAND | MODIFIER_SHIFT, &extend) == COMMAND_REDO);
    CHECK(keymap_command('a', 0, &extend) == COMMAND_REDO && keymap_command(KEY_F8, 0, &extend) == COMMAND_UNDO);
    CHECK(shows_shortcut(COMMAND_REDO, '+', MODIFIER_COMMAND | MODIFIER_SHIFT));
    CHECK(!shows_shortcut(COMMAND_COPY, 'c', MODIFIER_COMMAND) && !shows_shortcut(COMMAND_NEWLINE, KEY_ENTER, 0));

    CHECK(complains("[edit]\nredo = 'cmd+f5'\n", "line 2: there is no key called “f5”: redo = 'cmd+f5'"));
    CHECK(complains("edit.redo = 'cmd+Z'", "line 1: there is no key called “Z”: edit.redo = 'cmd+Z'"));
    CHECK(complains("edit.redo = 'cmd+'", "line 1: there is no key called “cmd+”: edit.redo = 'cmd+'"));
    CHECK(complains("edit.redo = ''", "line 1: there is no key called “”: edit.redo = ''"));
    CHECK(complains("edit.redo = 'super+z'", "line 1: there is no modifier called “super”: edit.redo = 'super+z'"));
    CHECK(complains("edit.redo = 'cmd+cmd+z'", "line 1: “cmd” is there twice: edit.redo = 'cmd+cmd+z'"));
    CHECK(complains("edit.rendo = 'a'", "line 1: there is no command called “rendo” in [edit]: edit.rendo = 'a'"));
    CHECK(complains("edti.redo = 'a'", "line 1: there is no command called “redo” in [edti]: edti.redo = 'a'"));
    CHECK(complains("redo = 'a'", "line 1: “redo” has to be in a section: redo = 'a'"));
    CHECK(complains("edit.redo = 1", "line 1: a command needs a shortcut or a list of them: edit.redo = 1"));
    CHECK(complains("edit.redo = [\n'a',\n1]", "line 3: a command needs a shortcut or a list of them: 1]"));
    CHECK(complains("[edit]\nredo = 'a'\nredo = 'b'\n", "line 3: duplicate key: redo = 'b'"));
    CHECK(complains("[edit]\nundo = 'cmd+shift+a'\nredo = 'shift+cmd+a'\n",
                    "line 3: “shift+cmd+a” is already the shortcut of “edit: undo”: redo = 'shift+cmd+a'"));
    // Only one way to write a name, or a command could be there twice.
    CHECK(complains("[edit]\nnew_line = 'a'\n'new line' = 'b'\n",
                    "line 3: there is no command called “new line” in [edit]: 'new line' = 'b'"));

    // A text that is wrong changes nothing.
    CHECK(shows_shortcut(COMMAND_REDO, '+', MODIFIER_COMMAND | MODIFIER_SHIFT));
    CHECK(keymap_read(keys, length, problem));
    free(keys);
}

static void check_pairs(const Editor *editor) {
    const Buffer *buffer = editor->buffer;
    size_t start = selection_start(&editor->selections[0]);
    size_t end = selection_end(&editor->selections[0]);

    for (size_t i = editor->pair_count; i-- > 0;) {
        Pair pair = editor->pairs[i];
        size_t close = buffer_length(buffer) - pair.close;
        char sides[2];
        CHECK(pair.open < start && end <= close && close < buffer_length(buffer));
        CHECK(buffer_read(buffer, pair.open, 1, &sides[0]) && buffer_read(buffer, close, 1, &sides[1]));
        CHECK(pairs_closing(sides[0]) == sides[1]);
        CHECK(buffer_line_at(buffer, pair.open) == buffer_line_at(buffer, close));
        start = pair.open;
        end = close + 1;
    }
}

static void fuzz(uint64_t seed) {
    static const char *const starts[] = {"", "a\n  b\n\tc", "x\r\n  y {\r\n", "é👩‍👩‍👧 漢\n\n\n  z"};
    static const char *const typed[] = {"a", " ", "é", "{", "👍🏽", "\n", "}", "(", ")", "\""};
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 3;
    const char *start = starts[seed % 4];
    Editor editor;
    set(&editor, start);

    for (int step = 0; step < 300; step++) {
        uint32_t action = random_number(&random);

        if (action % 3 == 0) {
            const char *text = typed[random_number(&random) % 10];
            pairs_type(&editor, text, strlen(text), true);
        } else {
            Command command = (Command)(COMMAND_LEFT + (int)(random_number(&random) % (COMMAND_PASTE - COMMAND_LEFT + 1)));
            editor_run(&editor, command, action % 2 == 0, 3);
        }

        size_t length = buffer_length(editor.buffer);
        CHECK(editor.selections[0].head <= length && editor.selections[0].anchor <= length);
        check_pairs(&editor);

        // Copying lines over and over would double the text without end.
        if (length > 20000) {
            editor_undo(&editor);
        }
    }

    for (int i = 0; i < 400; i++) {
        editor_undo(&editor);
        check_pairs(&editor);
    }

    CHECK(buffer_length(editor.buffer) == strlen(start));
    char text[64];
    buffer_read(editor.buffer, 0, sizeof text, text);
    CHECK(memcmp(text, start, strlen(start)) == 0);
    editor_close(&editor);
}

static void fuzz_pairs(uint64_t seed) {
    static const char *const typed[] = {"a", " ", "(", ")", "[", "]", "\"", "'"};
    static const Command commands[] = {
        COMMAND_LEFT, COMMAND_RIGHT, COMMAND_DELETE_LEFT, COMMAND_DELETE_RIGHT,     COMMAND_NEWLINE,
        COMMAND_UNDO, COMMAND_UNDO,  COMMAND_REDO,        COMMAND_DELETE_WORD_LEFT, COMMAND_INDENT,
    };
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 5;
    Editor editor;
    set(&editor, "x|\n)");

    for (int step = 0; step < 500; step++) {
        uint32_t action = random_number(&random);

        if (action % 5 < 3) {
            pairs_type(&editor, typed[random_number(&random) % 8], 1, true);
        } else {
            editor_run(&editor, commands[random_number(&random) % 10], action % 7 == 0, 1);
        }

        check_pairs(&editor);
    }

    while (editor.history.past.count > 0) {
        editor_undo(&editor);
        check_pairs(&editor);
    }

    char text[3];
    CHECK(buffer_length(editor.buffer) == 3 && buffer_read(editor.buffer, 0, 3, text) == 3);
    CHECK(memcmp(text, "x\n)", 3) == 0);
    editor_close(&editor);
}

static void test_indenting_leaves_few_pieces(void) {
    enum { LINES = 10000 };
    char *text = malloc(2 * LINES);

    for (size_t i = 0; i < LINES; i++) {
        memcpy(text + 2 * i, "a\n", 2);
    }

    Editor editor;
    editor_open(&editor, text, 2 * LINES);
    editor_select(&editor, 0, 2 * LINES);
    editor_run(&editor, COMMAND_INDENT, false, 1);
    CHECK(buffer_length(editor.buffer) == 6 * LINES && editor.buffer->root->pieces < LINES);
    editor_run(&editor, COMMAND_OUTDENT, false, 1);
    CHECK(buffer_length(editor.buffer) == 2 * LINES && editor.buffer->root->pieces < LINES);
    editor_close(&editor);
}

static void test_indenting_copies_no_long_lines(size_t line_length) {
    enum { LENGTH = 24000 };
    char *text = malloc(LENGTH);

    for (size_t i = 0; i < LENGTH; i++) {
        text[i] = i % line_length == line_length - 1 ? '\n' : 'a';
    }

    Editor editor;
    editor_open(&editor, text, LENGTH);
    editor_select(&editor, 0, LENGTH);
    editor_run(&editor, COMMAND_INDENT, false, 1);
    CHECK(buffer_length(editor.buffer) == LENGTH + LENGTH / line_length * 4);
    CHECK(editor.buffer->storage->block_count * PIECE_LIMIT < LENGTH / 4);
    editor_close(&editor);
}

static void test_indenting_blank_lines(void) {
    Editor editor;
    set(&editor, "^\n\r\n\n|");
    editor_run(&editor, COMMAND_INDENT, false, 1);
    editor_run(&editor, COMMAND_OUTDENT, false, 1);
    expect(&editor, "^\n\r\n\n|");
    CHECK(editor.history.past.count == 0);
    editor_close(&editor);
}

static void test_typing_around_an_empty_outdent(void) {
    Editor editor;
    set(&editor, "|");
    editor_insert(&editor, "a", 1, EDIT_TYPE);
    editor_run(&editor, COMMAND_OUTDENT, false, 1);
    editor_insert(&editor, "b", 1, EDIT_TYPE);
    editor_undo(&editor);
    expect(&editor, "|");
    editor_close(&editor);
}

static void change_each_line(Editor *editor, bool in) {
    Lines lines = selected_lines(editor, &editor->selections[0]);

    for (size_t line = lines.first; line <= lines.last; line++) {
        size_t start = buffer_line_start(editor->buffer, line);
        size_t end = buffer_line_end(editor->buffer, line);
        size_t width = editor->indent_with_tabs ? 1 : (size_t)editor->tab_width;

        if (in && (start < end || lines.first == lines.last)) {
            editor_change(editor, start, start, editor->indent_with_tabs ? "\t" : "        ", width);
        }

        for (int i = 0; !in && i < editor->tab_width; i++) {
            char byte = 0;
            buffer_read(editor->buffer, start, 1, &byte);

            if (byte == ' ' || byte == '\t') {
                editor_change(editor, start, start + 1, "", 0);
            }

            if (byte != ' ') {
                break;
            }
        }
    }
}

static char *text_of(const Editor *editor) {
    size_t length = buffer_length(editor->buffer);
    char *text = malloc(length + 1);
    text[buffer_read(editor->buffer, 0, length, text)] = 0;

    return text;
}

static void check_same(const Editor *editor, const Editor *expected) {
    char *text = text_of(editor);
    char *wanted = text_of(expected);
    CHECK(strcmp(text, wanted) == 0);
    CHECK(editor->selections[0].anchor == expected->selections[0].anchor);
    CHECK(editor->selections[0].head == expected->selections[0].head);
    free(text);
    free(wanted);
}

static void fuzz_indents(uint64_t seed) {
    static const char *const parts[] = {"\n", "\r\n", "\r", " ", "    ", "\t", " \t", "a", "é", "a line longer than a block, or so"};
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 11;
    char start[4096] = "";
    size_t length = 0;

    for (uint32_t i = random_number(&random) % 100; i > 0; i--) {
        const char *part = parts[random_number(&random) % 10];
        memcpy(start + length, part, strlen(part) + 1);
        length += strlen(part);
    }

    Editor editor;
    Editor expected;
    editor_open(&editor, strdup(start), length);
    editor_open(&expected, strdup(start), length);

    for (int step = 0; step < 6; step++) {
        size_t limit = buffer_length(editor.buffer) + 1;
        size_t anchor = random_number(&random) % limit;
        size_t head = random_number(&random) % limit;
        bool in = random_number(&random) % 2;
        size_t steps = editor.history.past.count;
        uint64_t revision = expected.revision;
        editor_select(&editor, anchor, head);
        editor_select(&expected, anchor, head);
        editor_run(&editor, in ? COMMAND_INDENT : COMMAND_OUTDENT, false, 1);
        change_each_line(&expected, in);
        check_same(&editor, &expected);
        CHECK(editor.history.past.count == steps + (expected.revision != revision));

        if (editor.history.past.count > steps) {
            editor_undo(&editor);
            CHECK(editor.selections[0].anchor == anchor && editor.selections[0].head == head);
            editor_redo(&editor);
            check_same(&editor, &expected);
        }
    }

    while (editor.history.past.count > 0) {
        editor_undo(&editor);
    }

    char *text = text_of(&editor);
    CHECK(strcmp(text, start) == 0);
    free(text);
    editor_close(&editor);
    editor_close(&expected);
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 40;
    test_commands();
    test_undo();
    test_indenting_leaves_few_pieces();
    test_indenting_copies_no_long_lines(24);
    test_indenting_copies_no_long_lines(100);
    test_indenting_blank_lines();
    test_typing_around_an_empty_outdent();
    test_pairs();
    test_pair_tracking();
    test_pair_deletion();
    test_pair_undo();
    test_goal_column();
    test_clipboard();
    test_find();
    test_find_other_forms();
    test_find_across_blocks();
    test_find_in_damaged_text();
    test_find_at_end_of_run();
    test_work_in_repeating_text();
    test_command_names();
    test_keymap();
    test_reading_keys();

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        fuzz(seed);
        fuzz_pairs(seed);
        fuzz_indents(seed);
        fuzz_find(seed);
    }

    printf("editor: passed, seeds %llu to %llu\n", (unsigned long long)first, (unsigned long long)(first + rounds - 1));
}
