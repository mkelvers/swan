#include "test.h"

#include "editor/find.h"
#include "editor/keymap.h"
#include "fake_platform.h"

// Editor states are written as text with `|` at the cursor and `^` at the other
// end of the selection.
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
        editor_insert(editor, text, 1, EDIT_TYPE);
    }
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

static void test_keymap(void) {
    bool extend;
    CHECK(keymap_command(KEY_LEFT, MODIFIER_SHIFT | MODIFIER_OPTION, &extend) == COMMAND_WORD_LEFT && extend);
    CHECK(keymap_command('z', MODIFIER_COMMAND | MODIFIER_SHIFT, &extend) == COMMAND_REDO && !extend);
    CHECK(keymap_command('c', MODIFIER_COMMAND | MODIFIER_SHIFT, &extend) == COMMAND_NONE);
    CHECK(keymap_command('a', 0, &extend) == COMMAND_NONE);
}

// Random commands must keep the cursor on the text, and undoing everything must
// bring back the exact original.
static void fuzz(uint64_t seed) {
    static const char *const starts[] = {"", "a\n  b\n\tc", "x\r\n  y {\r\n", "é👩‍👩‍👧 漢\n\n\n  z"};
    static const char *const typed[] = {"a", " ", "é", "{", "👍🏽", "\n"};
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 3;
    const char *start = starts[seed % 4];
    Editor editor;
    set(&editor, start);

    for (int step = 0; step < 300; step++) {
        uint32_t action = random_number(&random);

        if (action % 3 == 0) {
            const char *text = typed[random_number(&random) % 6];
            editor_insert(&editor, text, strlen(text), EDIT_TYPE);
        } else {
            Command command = (Command)(COMMAND_LEFT + (int)(random_number(&random) % (COMMAND_PASTE - COMMAND_LEFT + 1)));
            editor_run(&editor, command, action % 2 == 0, 3);
        }

        size_t length = buffer_length(editor.buffer);
        CHECK(editor.selections[0].head <= length && editor.selections[0].anchor <= length);

        // Copying lines over and over would double the text without end.
        if (length > 20000) {
            editor_undo(&editor);
        }
    }

    for (int i = 0; i < 400; i++) {
        editor_undo(&editor);
    }

    CHECK(buffer_length(editor.buffer) == strlen(start));
    char text[64];
    buffer_read(editor.buffer, 0, sizeof text, text);
    CHECK(memcmp(text, start, strlen(start)) == 0);
    editor_close(&editor);
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 40;
    test_commands();
    test_undo();
    test_goal_column();
    test_clipboard();
    test_find();
    test_keymap();

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        fuzz(seed);
    }

    printf("editor: passed, seeds %llu to %llu\n", (unsigned long long)first, (unsigned long long)(first + rounds - 1));
}
