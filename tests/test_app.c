#include "examples.h"

#include "app.h"
#include "fake_server.h"
#include "view/theme.h"

#include <math.h>


enum { SAVE = 0, DONT_SAVE = 1, CANCEL = 2 };

static void start(const char *path) {
    app_start(path);
    app_resize(800, 600, 2);
}

static void stop(void) {
    fake_finish_work();
    app_stop();
    fake_reset();
}

static void type(const char *text) {
    app_text(text, strlen(text), NO_REPLACEMENT, NO_REPLACEMENT);
}

static void test_open_edit_save(void) {
    fake_file("/a.txt", "hello");
    start("/a.txt");
    CHECK(strcmp(fake.title, "/a.txt") == 0 && !fake.modified);
    CHECK(app_key(KEY_END, 0));
    type(" world");
    CHECK(fake.modified);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake_contents("/a.txt"), "hello world") == 0);
    CHECK(!fake.modified && fake.questions == 0);
    app_command(COMMAND_UNDO);
    CHECK(fake.modified);
    app_command(COMMAND_REDO);
    CHECK(!fake.modified);
    stop();
}

static void test_typing_during_save(void) {
    fake_file("/a.txt", "");
    start("/a.txt");
    type("one");
    app_command(COMMAND_SAVE);
    type(" two");
    fake_finish_work();
    CHECK(strcmp(fake_contents("/a.txt"), "one") == 0 && fake.modified);
    app_command(COMMAND_SAVE);
    type("!");
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake_contents("/a.txt"), "one two!") == 0 && !fake.modified);
    stop();
}

static void test_failed_save_keeps_work(void) {
    fake_file("/a.txt", "old");
    start("/a.txt");
    type("new ");
    fake.writes_fail = true;
    fake_answer(SAVE);
    CHECK(!app_may_close());
    fake_finish_work();
    CHECK(!fake.quit && fake.modified);
    CHECK(strcmp(fake_contents("/a.txt"), "old") == 0);
    CHECK(strstr(fake.last_question, "Couldn’t save"));
    fake_wait(5);
    CHECK(strstr(fake_contents("/recovery/this-run"), "new old"));
    stop();
}

static void test_closing(void) {
    fake_file("/a.txt", "x");
    start("/a.txt");
    CHECK(app_may_close());
    type("y");
    fake_answer(CANCEL);
    CHECK(!app_may_close() && !fake.quit);
    fake_answer(SAVE);
    CHECK(!app_may_close() && !fake.quit);
    fake_finish_work();
    CHECK(fake.quit && strcmp(fake_contents("/a.txt"), "yx") == 0);
    CHECK(app_may_close());
    stop();

    start(NULL);
    type("scrap");
    fake_answer(DONT_SAVE);
    CHECK(app_may_close());
    stop();
}

static void test_changed_on_disk(void) {
    fake_file("/a.txt", "one\ntwo");
    start("/a.txt");
    fake_file("/a.txt", "theirs");
    type("mine ");
    fake_answer(1);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake_contents("/a.txt"), "theirs") == 0 && fake.modified);
    fake_answer(0);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake_contents("/a.txt"), "mine one\ntwo") == 0);

    // Without edits of our own, the new version is simply picked up.
    fake_file("/a.txt", "fresh");
    app_set_active(true);
    app_command(COMMAND_SELECT_ALL);
    app_command(COMMAND_COPY);
    CHECK(strcmp(fake.clipboard, "fresh") == 0);
    stop();
}

static void test_new_document(void) {
    start(NULL);
    type("text");
    fake_choose(NULL);
    app_command(COMMAND_SAVE);
    CHECK(fake.modified);
    fake_choose("/new.txt");
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake_contents("/new.txt"), "text") == 0 && strcmp(fake.title, "/new.txt") == 0);

    // Save As while another save runs still asks where to save.
    type("more ");
    app_command(COMMAND_SAVE);
    fake_choose("/other.txt");
    app_command(COMMAND_SAVE_AS);
    fake_finish_work();
    CHECK(fake_contents("/other.txt") && strcmp(fake.title, "/other.txt") == 0);
    stop();
}

static void test_recovery(void) {
    fake_file("/a.txt", "saved");
    start("/a.txt");
    type("unsaved ");
    fake_wait(1.1);
    const char *recovery = fake_contents("/recovery/this-run");
    CHECK(recovery && strstr(recovery, "/a.txt") && strstr(recovery, "unsaved saved"));
    fake_file("/recovery/crashed", recovery);

    // Saving makes the recovery file pointless, so it goes away.
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(!fake_contents("/recovery/this-run"));
    app_stop();

    fake.orphan = "/recovery/crashed";
    fake_answer(0);
    start(NULL);
    CHECK(fake.modified && strcmp(fake.title, "/a.txt") == 0);
    CHECK(fake_contents("/recovery/crashed"));
    fake_wait(1.1);
    CHECK(!fake_contents("/recovery/crashed") && strstr(fake_contents("/recovery/this-run"), "unsaved saved"));

    // The file moved on after the crash, so saving over it needs a decision.
    fake_answer(0);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake_contents("/a.txt"), "unsaved saved") == 0);
    app_stop();

    fake_file("/recovery/broken", "swan-recovery 1 0 0 0 0 999999\nshort");
    fake.orphan = "/recovery/broken";
    start(NULL);
    CHECK(!fake.modified && fake_contents("/recovery/broken"));
    stop();
}

static void test_encodings(void) {
    fake_file("/mark.txt", "\xEF\xBB\xBFhi");
    start("/mark.txt");
    type("x");
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake_contents("/mark.txt"), "\xEF\xBB\xBFxhi") == 0);
    stop();

    fake_file_bytes("/wide.txt", "\xFF\xFEh\0", 4);
    start("/wide.txt");
    CHECK(strcmp(fake.title, "") == 0 && strstr(fake.last_question, "Couldn’t open"));
    stop();

    fake_file("/broken.txt", "a\xFF\xC3");
    start("/broken.txt");
    app_draw();
    type("b");
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake_contents("/broken.txt"), "ba\xFF\xC3") == 0);
    stop();
}

static void test_find(void) {
    fake_file("/a.txt", "cat dog\nCat");
    start("/a.txt");
    app_command(COMMAND_FIND);
    type("cat");
    InputContext context = app_input_context();
    CHECK(context.length == 3 && memcmp(context.text, "cat", 3) == 0);
    CHECK(app_key(KEY_ENTER, 0));
    CHECK(app_key(KEY_ESCAPE, 0));
    app_command(COMMAND_COPY);
    CHECK(strcmp(fake.clipboard, "Cat") == 0);
    app_command(COMMAND_FIND_NEXT);
    app_command(COMMAND_COPY);
    CHECK(strcmp(fake.clipboard, "cat") == 0);
    CHECK(!fake.modified);
    stop();

    // Editing while the bar is open must not leave it pointing past the text.
    fake_file("/a.txt", "some words here");
    start("/a.txt");
    app_key(KEY_END, 0);
    app_command(COMMAND_FIND);
    type("x");
    app_draw();
    app_mouse_down(300, 300, 1, false);
    app_mouse_up();
    app_command(COMMAND_SELECT_ALL);
    app_command(COMMAND_DELETE_LEFT);
    app_command(COMMAND_FIND);
    app_command(COMMAND_DELETE_LEFT);
    app_key(KEY_ESCAPE, 0);
    type("new");
    app_command(COMMAND_SELECT_ALL);
    app_command(COMMAND_COPY);
    CHECK(strcmp(fake.clipboard, "new") == 0);
    stop();
}

static void test_input_methods(void) {
    fake_file("/a.txt", "caf");
    start("/a.txt");
    app_key(KEY_END, 0);
    app_compose("´", 2, 2);
    CHECK(!fake.modified);
    app_text("é", 2, NO_REPLACEMENT, NO_REPLACEMENT);

    // Holding a key offers accents that replace the letter just typed.
    InputContext context = app_input_context();
    CHECK(context.selection_start == 5 && context.base == 0);
    app_text("e", 1, 3, 5);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake_contents("/a.txt"), "cafe") == 0);
    stop();
}

static void test_pairs(void) {
    start(NULL);
    type("(");
    CHECK(app_input_context().length == 2);
    type("a");
    type(")");
    app_key(KEY_ENTER, 0);

    // What an input method produces is left as it is.
    app_compose("(", 1, 1);
    type("(");
    app_text("[", 1, 4, 5);
    app_command(COMMAND_SELECT_ALL);
    app_command(COMMAND_COPY);
    CHECK(strcmp(fake.clipboard, "(a)\n[") == 0);
    app_command(COMMAND_FIND);
    type("(");
    CHECK(app_input_context().length == 1);
    stop();
}

static void check_typing(const char *path, const char *typed, const char *expected) {
    fake_file(path, "");
    start(path);

    for (const char *c = typed; *c; c++) {
        if (*c == '\n') {
            app_key(KEY_ENTER, 0);
        } else {
            type((char[]){*c, 0});
        }
    }

    app_command(COMMAND_SELECT_ALL);
    app_command(COMMAND_COPY);

    if (strcmp(fake.clipboard, expected) != 0) {
        fprintf(stderr, "%s\nexpected: %s\n  actual: %s\n", path, expected, fake.clipboard);
        abort();
    }

    stop();
}

// The second line is what typing the first one gives.
static void test_pairs_of_language(const char *path, const Example *examples, size_t count) {
    for (size_t i = 0; i < count; i++) {
        check_typing(path, examples[i].first, examples[i].second);
    }
}

static void test_pairs_in_code(void) {
    for_each_language("pairs", test_pairs_of_language);
    check_typing("/a.c", "// (a\n[", "// (a\n[]");

    // Selected text is still wrapped.
    fake_file("/a.c", "// a");
    start("/a.c");
    app_command(COMMAND_SELECT_ALL);
    type("(");
    app_command(COMMAND_UNDO);
    app_command(COMMAND_LINE_END);
    app_key(KEY_LEFT, MODIFIER_SHIFT);
    type("(");
    app_command(COMMAND_SELECT_ALL);
    app_command(COMMAND_COPY);
    CHECK(strcmp(fake.clipboard, "// (a)") == 0);
    stop();
}

static void test_mouse(void) {
    fake_file("/a.txt", "one two\nthree\n");
    start("/a.txt");
    app_draw();
    Box box = app_cursor_box();
    float cell = 13 * 0.6f;
    float y = box.y + box.height / 2;
    app_mouse_down(box.x + cell * 5, y, 2, false);
    app_mouse_up();
    app_command(COMMAND_COPY);
    CHECK(strcmp(fake.clipboard, "two") == 0);
    app_mouse_down(box.x + cell * 1.1f, y, 1, false);
    app_mouse_drag(box.x + cell * 2.9f, y + box.height);
    app_mouse_up();
    app_command(COMMAND_COPY);
    CHECK(strcmp(fake.clipboard, "ne two\nthr") == 0);
    app_mouse_down(box.x, y, 3, false);
    app_mouse_up();
    app_command(COMMAND_COPY);
    CHECK(strcmp(fake.clipboard, "one two\n") == 0);
    stop();
}

static uint32_t color_of(char character) {
    const Frame *frame = app_draw();

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];

        if (item->text_length == 1 && frame->text[item->text] == character) {
            return item->color;
        }
    }

    CHECK(!"not on screen");

    return 0;
}

static void test_colors(void) {
    fake_file("/a.txt", "return x;");
    start("/a.txt");

    for (int dark = 0; dark < 2; dark++) {
        app_set_dark(dark);
        const Theme *theme = theme_for(dark);
        CHECK(color_of('x') == theme->text && color_of('r') == theme->text);
    }

    // Saving it under another name decides the language again.
    type("/");
    fake_choose("/a.c");
    app_command(COMMAND_SAVE_AS);
    fake_finish_work();
    const Theme *theme = theme_for(true);
    type("/ ");
    CHECK(color_of('x') == theme->kinds[KIND_COMMENT]);
    app_command(COMMAND_SELECT_ALL);
    type("return x;");
    CHECK(color_of('x') == theme->kinds[KIND_TEXT] && color_of('r') == theme->kinds[KIND_KEYWORD]);
    app_command(COMMAND_UNDO);
    CHECK(color_of('x') == theme->kinds[KIND_COMMENT]);
    app_command(COMMAND_REDO);
    CHECK(color_of('r') == theme->kinds[KIND_KEYWORD]);
    stop();
}

static void test_idle(void) {
    start(NULL);
    fake_wait(60);
    app_set_active(false);
    app_draw();
    stop();
}

static void fuzz(uint64_t seed) {
    static const char *const typed[] = {"a", "é", "\t", "漢字", "👩‍👩‍👧", "x\ny", " ", "\xFF", "\x01", "(", "\""};
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 9;
    fake_file("/a.c", "int main(void) {\n\treturn 0;\n}\n\n漢字 👍🏽 a\r\n");
    start("/a.c");

    for (int step = 0; step < 400; step++) {
        const char *text = typed[random_number(&random) % 11];
        float x = (float)(random_number(&random) % 900) - 50;
        float y = (float)(random_number(&random) % 700) - 50;
        Command command = (Command)(1 + random_number(&random) % COMMAND_ZOOM_RESET);
        bool asks = command == COMMAND_NEW || command == COMMAND_OPEN || command == COMMAND_SAVE ||
                    command == COMMAND_SAVE_AS;

        switch (random_number(&random) % 9) {
        case 0:
        case 1:
            type(text);
            break;
        case 2:
        case 3:
            app_command(asks ? COMMAND_LEFT : command);
            break;
        case 4:
            app_mouse_down(x, y, 1 + (int)(random_number(&random) % 3), random_number(&random) % 2);
            app_mouse_drag(y, x);
            app_mouse_up();
            break;
        case 5:
            app_scroll(x, y);
            break;
        case 6:
            app_compose(text, strlen(text), 1);
            break;
        case 7:
            app_resize(fmaxf(120, x), fmaxf(80, y), 1 + (float)(random_number(&random) % 2));
            break;
        default:
            fake_wait(0.2);
            break;
        }

        const Frame *frame = app_draw();
        Box cursor = app_cursor_box();
        CHECK(isfinite(cursor.x) && isfinite(cursor.y));
        CHECK(frame->count > 0 && frame->count < 200000);

        for (size_t i = 0; i < frame->count; i++) {
            const DrawItem *item = &frame->items[i];
            CHECK(isfinite(item->x) && isfinite(item->y) && isfinite(item->width) && isfinite(item->height));
            CHECK(item->text + item->text_length <= frame->text_length);
        }

        InputContext context = app_input_context();
        CHECK(context.selection_start <= context.selection_end && context.selection_end <= context.length);
    }

    stop();
}

static bool shows(const char *wanted) {
    const Frame *frame = app_draw();
    char *text = calloc(frame->text_length + 1, 1);
    char letters[256];
    size_t length = 0;
    memcpy(text, frame->text, frame->text_length);

    // Spaces aren't drawn.
    for (; *wanted; wanted++) {
        if (*wanted != ' ') {
            letters[length++] = *wanted;
        }
    }

    letters[length] = 0;
    bool found = strstr(text, letters);
    free(text);

    return found;
}

static size_t cursor_offset(void) {
    InputContext context = app_input_context();

    return context.base + context.selection_start;
}

static void test_problems(void) {
    fake_file("/a.c", "int a = one;\nint b = two;\n");
    start("/a.c");
    begin_server("{\"textDocumentSync\":2}");
    const SaidProblem problems[] = {{0, 8, 11, 1, "one is unknown"}, {1, 8, 11, 2, "two is unknown"}, {0}};
    say_problems("file:///a.c", 1, problems);
    // The message of the cursor's line is next to it.
    CHECK(shows("one is unknown") && !shows("two is unknown"));
    CHECK(app_key(KEY_DOWN, 0) && shows("two is unknown") && !shows("one is unknown"));

    CHECK(app_key(KEY_F8, 0) && cursor_offset() == 21 && shows("two is unknown"));
    CHECK(app_key(KEY_F8, 0) && cursor_offset() == 8 && shows("one is unknown"));
    CHECK(app_key(KEY_F8, MODIFIER_SHIFT) && cursor_offset() == 21);

    // Escape closes what F8 opened, and keeps the cursor.
    size_t open = app_draw()->count;
    CHECK(app_key(KEY_ESCAPE, 0) && app_draw()->count != open && cursor_offset() == 21);

    // The mouse has to rest on a problem.
    app_command(COMMAND_DOCUMENT_END);
    Box cursor = app_cursor_box();
    CHECK(!shows("one is unknown"));
    float cell = 13 * 0.6f;
    float x = cursor.x + 9.5f * cell;
    float y = cursor.y - 1.5f * cursor.height;
    app_mouse_move(x, y);
    fake_wait(0.2);
    CHECK(!shows("one is unknown"));
    fake_wait(0.3);
    CHECK(shows("one is unknown"));
    app_mouse_move(x + cell, y);
    CHECK(shows("one is unknown"));
    app_mouse_move(x + 4 * cell, y);
    fake_wait(1);
    CHECK(!shows("one is unknown"));

    // While typing, the message waits.
    CHECK(app_key(KEY_UP, 0) && shows("two is unknown"));
    type("x");
    CHECK(!shows("two is unknown"));
    fake_wait(2);
    CHECK(shows("two is unknown"));
    stop();
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 20;
    use_languages("build/home");
    test_open_edit_save();
    test_typing_during_save();
    test_failed_save_keeps_work();
    test_closing();
    test_changed_on_disk();
    test_new_document();
    test_recovery();
    test_encodings();
    test_find();
    test_input_methods();
    test_pairs();
    test_pairs_in_code();
    test_mouse();
    test_colors();
    test_idle();
    test_problems();

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        fuzz(seed);
    }

    printf("app: passed, seeds %llu to %llu\n", (unsigned long long)first, (unsigned long long)(first + rounds - 1));
}
