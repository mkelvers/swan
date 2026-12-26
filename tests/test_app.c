#include "examples.h"

#include "app.h"
#include "documents/tabs.h"
#include "fake_server.h"
#include "sides.h"
#include "view/file_icons.h"
#include "view/theme.h"
#include "workspace.h"

#include <math.h>
#include <sys/wait.h>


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

static bool shows(const char *wanted);

// The title has the name of the workspace, so it doesn't say which file is current.
static const char *current_path(void) {
    return !current_tab() ? fake.title : app.left.path ? app.left.path : "";
}

// Files are fake here, so an install would be missing some. Later runs would take it for a complete one.
static void test_missing_language(void) {
    char home[] = "build/empty-home-XXXXXX";
    CHECK(mkdtemp(home));
    link_folder("languages", home, ".swan");
    // Swan looks for languages once, so this needs a Swan of its own.
    pid_t child = fork();
    CHECK(child >= 0);

    if (child == 0) {
        CHECK(setenv("HOME", home, 1) == 0);
        start(NULL);
        stop();
        _exit(0);
    }

    int result;
    char path[PATH_MAX];
    CHECK(waitpid(child, &result, 0) == child && result == 0);
    snprintf(path, sizeof path, "%s/Library", home);
    CHECK(access(path, F_OK) != 0);
    snprintf(path, sizeof path, "%s/.swan", home);
    CHECK(unlink(path) == 0 && rmdir(home) == 0);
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

static void test_start_view(void) {
    start(NULL);
    CHECK(fake.start_shown && app_draw()->count == 0);

    // There is no document, so nothing can change or save one.
    type("lost");
    app_compose("x", 1, 1);
    app_mouse_down(100, 5, 1, false);
    app_mouse_up();
    app_command(COMMAND_PASTE);
    app_command(COMMAND_FIND);
    app_command(COMMAND_SAVE);
    CHECK(!app_over_text(100, 5) && app_draw()->count == 0);
    CHECK(app_allows(COMMAND_OPEN) && app_allows(COMMAND_NEW) && !app_allows(COMMAND_SAVE));
    CHECK(fake.start_shown && !fake.modified && fake.questions == 0 && app_may_close());

    app_command(COMMAND_OPEN);
    CHECK(fake.start_shown);

    fake_file("/a.txt", "hello");
    fake_choose("/a.txt");
    CHECK(app_key(KEY_ENTER, 0));
    CHECK(!fake.start_shown && strcmp(fake.title, "/a.txt") == 0 && app_draw()->count > 0);
    CHECK(app_input_context().length == 5 && app_allows(COMMAND_SAVE));
    stop();

    start(NULL);
    app_command(COMMAND_NEW);
    CHECK(!fake.start_shown && app_input_context().length == 0);
    stop();
}

static void test_workspace(void) {
    fake.folder = "/project";
    start(NULL);
    CHECK(!workspace_folder());

    // Opening it opens no file, and only the empty editor is left.
    fake_choose("/project");
    CHECK(app_key(KEY_ENTER, 0));
    CHECK(strcmp(workspace_folder(), "/project") == 0);
    CHECK(!fake.start_shown && strcmp(current_path(), "/project") == 0);
    type("lost");
    app_mouse_down(100, 5, 1, false);
    app_mouse_up();
    CHECK(app_input_context().length == 0 && !fake.modified && !app_allows(COMMAND_SAVE) && !app_close_tab());
    fake_file("/project/a.txt", "hello");
    fake_choose("/project/a.txt");
    app_command(COMMAND_OPEN);
    CHECK(strcmp(fake.chosen_in, "/project") == 0);
    CHECK(!fake.start_shown && strcmp(current_path(), "/project/a.txt") == 0);

    // A new file begins in it.
    app_command(COMMAND_NEW);
    type("new");
    fake_choose("/project/b.txt");
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake.chosen_in, "/project") == 0 && strcmp(fake_contents("/project/b.txt"), "new") == 0);

    // A file from elsewhere leaves it open, and a copy of that file belongs where it was.
    fake_file("/downloads/c.txt", "other");
    app_open("/downloads/c.txt");
    CHECK(strcmp(current_path(), "/downloads/c.txt") == 0 && strcmp(workspace_folder(), "/project") == 0);
    app_command(COMMAND_SAVE_AS);
    CHECK(strcmp(fake.chosen_in, "") == 0);

    // Closing the last file doesn't close it.
    CHECK(app_close_tab() && app_close_tab() && app_close_tab() && !app_close_tab());
    CHECK(!fake.start_shown && strcmp(current_path(), "/project") == 0 && strcmp(workspace_folder(), "/project") == 0);

    // Another folder takes its place, but unsaved work comes first.
    app_open("/downloads/c.txt");
    type("my ");
    app_command(COMMAND_FIND);
    fake.folder = "/second/";
    fake_answer(CANCEL);
    app_open("/second/");
    CHECK(fake.modified && strcmp(workspace_folder(), "/project") == 0);
    fake_answer(DONT_SAVE);
    app_open("/second/");
    CHECK(!fake.start_shown && !fake.modified && fake.lists > 0);
    CHECK(strcmp(workspace_folder(), "/second") == 0 && strcmp(current_path(), "/second") == 0);
    CHECK(strcmp(fake_contents("/downloads/c.txt"), "other") == 0);
    stop();
    CHECK(!workspace_folder());

    fake.folder = "/";
    start("/");
    CHECK(!fake.start_shown && strcmp(workspace_folder(), "/") == 0);
    stop();

    // Without one, dialogs begin where the system likes.
    start("/a.txt");
    app_command(COMMAND_OPEN);
    CHECK(!workspace_folder() && strcmp(fake.chosen_in, "") == 0);

    // The start view comes back once nothing is open.
    CHECK(!fake.start_shown && app_close_tab() && fake.start_shown && !app_close_tab());
    stop();
}

static void run_action(const char *name) {
    app_command(COMMAND_PANEL);
    type(name);
    app_key(KEY_ENTER, 0);
}

static void test_closing_workspace(void) {
    fake.folder = "/project";
    fake_file("/project/a.txt", "a");
    start("/project");
    app_open("/project/a.txt");
    type("my ");
    fake_answer(CANCEL);
    run_action("workspace: close");
    CHECK(strcmp(workspace_folder(), "/project") == 0 && fake.modified);
    fake_answer(DONT_SAVE);
    run_action("workspace: close");
    CHECK(!workspace_folder() && fake.start_shown && !app_close_tab() && app_draw()->count == 0);

    // Without a workspace there is nothing to close, not even the files.
    app_open("/project/a.txt");
    run_action("workspace: close");
    CHECK(!fake.start_shown && strcmp(current_path(), "/project/a.txt") == 0);

    // The same workspace again closes the files too.
    app_open("/project");
    app_open("/project/a.txt");
    app_open("/project");
    CHECK(!app_close_tab() && strcmp(workspace_folder(), "/project") == 0);
    stop();
}

static size_t cursor_offset(void);

static bool holds(const char *text) {
    app_command(COMMAND_SELECT_ALL);
    app_command(COMMAND_COPY);

    return strcmp(fake.clipboard, text) == 0;
}

static void test_tabs(void) {
    char many[4000] = {0};

    for (int i = 0; i < 1000; i++) {
        memcpy(many + strlen(many), "a\n", 2);
    }

    fake_file("/a.txt", many);
    fake_file("/b.txt", "bee");
    fake_file("/c.txt", "sea");
    start("/a.txt");
    app_command(COMMAND_DOCUMENT_END);
    type("end");
    size_t cursor = cursor_offset();
    double scrolled = app.left.view.scroll_y;
    CHECK(scrolled > 0);

    // Opening another file keeps the first one as it was, without a question.
    app_open("/b.txt");
    CHECK(strcmp(current_path(), "/b.txt") == 0 && !fake.modified && fake.questions == 0 && app.left.view.scroll_y == 0);
    type("my ");
    app_open("/a.txt");
    CHECK(strcmp(current_path(), "/a.txt") == 0 && fake.modified && cursor_offset() == cursor);
    CHECK(app.left.view.scroll_y == scrolled && tab_count() == 2);
    app_command(COMMAND_UNDO);
    CHECK(!fake.modified);
    app_command(COMMAND_REDO);
    CHECK(fake.modified);

    // A new tab comes after the current one, and the keys go by place.
    app_open("/c.txt");
    CHECK(app_key('3', MODIFIER_COMMAND) && strcmp(current_path(), "/b.txt") == 0 && holds("my bee"));
    CHECK(app_key('1', MODIFIER_COMMAND) && strcmp(current_path(), "/a.txt") == 0);
    CHECK(app_key('3', MODIFIER_COMMAND) && strcmp(current_path(), "/b.txt") == 0);

    // A place without a tab changes nothing.
    CHECK(app_key('4', MODIFIER_COMMAND) && app_key('9', MODIFIER_COMMAND) && strcmp(current_path(), "/b.txt") == 0);

    // It works from the field to find something too.
    app_command(COMMAND_FIND);
    CHECK(app_key('2', MODIFIER_COMMAND) && strcmp(current_path(), "/c.txt") == 0);
    app_command(COMMAND_CANCEL);

    // Text that is still being composed doesn't come along.
    app_compose("x", 1, 1);
    app_command(COMMAND_FIRST_TAB);
    CHECK(app_input_context().composition->length == 0);
    app_command(COMMAND_FIRST_TAB + 1);
    CHECK(app_input_context().composition->length == 0 && holds("sea"));

    // The window and its text may change in the meantime.
    app_resize(500, 400, 2);
    app_command(COMMAND_ZOOM_IN);
    app_open("/a.txt");
    CHECK(app.left.view.width == 500 && app.left.view.scroll_y > scrolled && app_draw()->count > 0);

    // So may a file.
    fake_file("/c.txt", "ocean");
    app_open("/c.txt");
    CHECK(holds("ocean"));

    // Only the current one closes, and the next one takes its place.
    CHECK(app_close_tab() && strcmp(current_path(), "/b.txt") == 0 && tab_count() == 2);
    fake_answer(CANCEL);
    CHECK(app_close_tab() && tab_count() == 2);
    fake_answer(SAVE);
    CHECK(app_close_tab() && tab_count() == 2);
    fake_finish_work();
    CHECK(tab_count() == 1 && strcmp(current_path(), "/a.txt") == 0 && strcmp(fake_contents("/b.txt"), "my bee") == 0);
    fake_answer(DONT_SAVE);
    CHECK(app_close_tab() && fake.start_shown && tab_count() == 0);
    stop();
}

static void test_saving_all(void) {
    fake.folder = "/project";
    fake_file("/a.txt", "a");
    fake_file("/b.txt", "b");
    start("/a.txt");
    type("my ");
    app_open("/b.txt");
    type("my ");
    app_command(COMMAND_NEW);
    type("scrap");
    app_open("/c.txt");

    // One question names all of them, and cancelling keeps them.
    fake_answer(CANCEL);
    app_open("/project");
    CHECK(fake.questions == 1 && tab_count() == 4 && !workspace_folder());
    CHECK(strcmp(fake.last_question, "Save changes to 3 files?") == 0);
    CHECK(strstr(fake.last_detail, "a.txt\nb.txt\nUntitled\n"));

    // So does not choosing where to save the new one. It is on screen by then.
    fake_answer(SAVE);
    app_open("/project");
    CHECK(strcmp(current_path(), "") == 0);
    fake_finish_work();
    CHECK(tab_count() == 4 && fake.modified && !workspace_folder());
    CHECK(strcmp(fake_contents("/a.txt"), "my a") == 0 && strcmp(fake_contents("/b.txt"), "my b") == 0);

    // A file that is open in another tab can't be written over.
    int questions = fake.questions;
    fake_choose("/a.txt");
    app_command(COMMAND_SAVE);
    CHECK(fake.questions == questions + 1 && strstr(fake.last_question, "is open in another tab") && fake.modified);
    fake_choose("/d.txt");
    fake_answer(SAVE);
    app_open("/project");
    CHECK(tab_count() == 4);
    fake_finish_work();
    CHECK(tab_count() == 0 && strcmp(workspace_folder(), "/project") == 0);
    CHECK(strcmp(fake_contents("/d.txt"), "scrap") == 0);

    // One that can't be saved keeps everything open.
    app_open("/a.txt");
    type("x");
    app_open("/b.txt");
    type("x");
    fake.writes_fail = true;
    fake_answer(SAVE);
    CHECK(!app_may_close());
    fake_finish_work();
    CHECK(!fake.quit && tab_count() == 2 && fake.modified);
    fake.writes_fail = false;

    // Text that was typed while it was being saved is asked about again.
    fake_answer(SAVE);
    CHECK(!app_may_close());
    type("y");
    fake_answer(DONT_SAVE);
    fake_finish_work();
    CHECK(fake.quit && strcmp(fake_contents("/b.txt"), "xmy b") == 0);
    stop();
}

static bool shows(const char *wanted) {
    const Frame *frame = app_draw();
    char *text = calloc(frame->text_length + 1, 1);
    char letters[256];
    size_t length = 0;

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];

        if (!item->icon) {
            strncat(text, frame->text + item->text, item->text_length);
        }
    }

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

static const DrawItem *item_of(const char *letter, int skipped) {
    const Frame *frame = app_draw();

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];
        bool same = item->text_length == strlen(letter) && memcmp(frame->text + item->text, letter, item->text_length) == 0;

        if (same && skipped-- == 0) {
            return item;
        }
    }

    CHECK(!"it isn't drawn");

    return NULL;
}

static bool is_drawn(const char *letter) {
    const Frame *frame = app_draw();

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];

        if (item->text_length == strlen(letter) && memcmp(frame->text + item->text, letter, item->text_length) == 0) {
            return true;
        }
    }

    return false;
}

static void click(float x, float y) {
    app_mouse_move(x, y);
    app_mouse_down(x, y, 1, false);
    app_mouse_up();
}

static void test_tab_bar(void) {
    fake_file("/first.c", "1");
    fake_file("/second.c", "2");
    start("/first.c");

    // It is there for a single file, above the text.
    float height = app.left.y;
    CHECK(height > 0 && shows("first.c") && app_cursor_box().y >= height && !app_over_text(100, height - 1));
    CHECK(app_over_text(100, height + 1));
    app_open("/second.c");
    CHECK(app.left.y == height && shows("first.csecond.c"));
    float y = height / 2;
    float first = item_of("f", 0)->x;
    float second = item_of("n", 0)->x;
    CHECK(item_of("f", 0)->color == theme_for(false)->muted && item_of("n", 0)->color == theme_for(false)->text);
    click(first, y);
    CHECK(strcmp(current_path(), "/first.c") == 0 && item_of("f", 0)->color == theme_for(false)->text);

    // The × shows only under the mouse, and moves nothing.
    app_mouse_leave();
    CHECK(!is_drawn("×"));
    app_mouse_move(second, y);
    CHECK(is_drawn("×") && item_of("n", 0)->x == second);
    float close = item_of("×", 0)->x + 2;
    CHECK(close > second && item_of("×", 0)->color == theme_for(false)->muted);
    app_mouse_move(close, y);
    CHECK(item_of("×", 0)->color == theme_for(false)->text);
    app_mouse_move(close, height + 50);
    CHECK(!is_drawn("×"));

    // It closes a tab that isn't current, and asks first if it has to.
    click(second, y);
    type("my ");
    click(first, y);
    fake_answer(CANCEL);
    click(close, y);
    CHECK(tab_count() == 2 && strstr(fake.last_question, "second.c") && strcmp(current_path(), "/first.c") == 0);
    fake_answer(DONT_SAVE);
    click(close, y);
    CHECK(tab_count() == 1 && strcmp(current_path(), "/first.c") == 0 && !is_drawn("×"));

    // Clicking beside the tabs does nothing.
    click(700, y);
    CHECK(tab_count() == 1 && cursor_offset() == 0);

    // Tabs that don't fit scroll, and the current one stays in sight until then.
    for (int i = 0; i < 12; i++) {
        app_command(COMMAND_NEW);
    }

    CHECK(!is_drawn("f") && is_drawn("U"));
    app_mouse_move(400, y);
    app_scroll(-100000, 0);
    CHECK(is_drawn("f") && app.left.view.scroll_x == 0);
    app_scroll(0, 100000);
    CHECK(!is_drawn("f"));
    app_key('1', MODIFIER_COMMAND);
    CHECK(is_drawn("f") && item_of("f", 0)->x == first);
    app_resize(100, 300, 2);
    app_command(COMMAND_FIRST_TAB + 5);
    CHECK(is_drawn("U") && !is_drawn("f"));
    app_resize(800, 600, 2);

    while (app_close_tab()) {
    }

    CHECK(app.left.y == 0 && app_draw()->count == 0);

    // A long name ends early.
    app_open("/a-very-long-name-that-goes-on-and-on-until-nobody-wants-to-read-it.txt");
    CHECK(is_drawn("…") && !shows("wants"));
    stop();
}

typedef struct {
    float x;
    float y;
    uint32_t color;
} Word;

// Where the sidebar has a name, which it doesn't if x is less than 0.
static Word listed(const char *name) {
    const Frame *frame = app_draw();
    size_t length = strlen(name);

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *first = &frame->items[i];
        size_t matched = 0;

        // It draws one character at a time, and each row on a line of its own.
        for (size_t j = i; j < frame->count && matched < length; j++) {
            const DrawItem *item = &frame->items[j];

            if (item->text_length == 0 || item->icon || item->y != first->y || item->x >= app.left.x ||
                strncmp(name + matched, frame->text + item->text, item->text_length) != 0) {
                break;
            }

            matched += item->text_length;
        }

        bool begins = i == 0 || frame->items[i - 1].y != first->y || frame->items[i - 1].text_length == 0 ||
                      frame->items[i - 1].icon;
        const DrawItem *next = &frame->items[i + length < frame->count ? i + length : i];
        bool ends = next->text_length == 0 || next->y != first->y;

        if (matched == length && begins && (ends || (unsigned char)name[0] >= 0x80)) {
            return (Word){first->x, first->y, first->color};
        }
    }

    return (Word){-1, -1, 0};
}

static bool is_listed(const char *name) {
    return listed(name).x >= 0;
}

static void click_name(const char *name) {
    Word word = listed(name);
    CHECK(word.x >= 0);
    click(word.x + 1, word.y + 1);
}

static bool is_above(const char *name, const char *other) {
    return is_listed(name) && is_listed(other) && listed(name).y < listed(other).y;
}

// The icon before a name.
static bool has_icon(const char *name, Icon icon) {
    const Frame *frame = app_draw();
    Word word = listed(name);

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];

        if (item->icon && item->y == word.y) {
            return item->x + item->width <= word.x && item->color == word.color && item->icon == icon.font &&
                   item->text_length == strlen(icon.character) &&
                   memcmp(frame->text + item->text, icon.character, item->text_length) == 0;
        }
    }

    return false;
}

static bool same_icon(const char *name, const char *other) {
    Icon icon = file_icon(name);
    Icon expected = file_icon(other);

    return icon.font == expected.font && strcmp(icon.character, expected.character) == 0;
}

static void test_file_icons(void) {
    const Icon closed = {ICON_ARROW, ARROW_CLOSED};
    const Icon open = {ICON_ARROW, ARROW_OPEN};
    CHECK(same_icon("what", "") && same_icon("a.unheard-of", "") && same_icon(".", "") && same_icon("...", ""));
    CHECK(same_icon("a.txt", "") && !same_icon("main.c", ""));
    CHECK(same_icon("main.c", "MAIN.C") && same_icon("a.b.c", "main.c") && !same_icon("c", "main.c"));
    CHECK(!same_icon("Main.hs", "") && !same_icon("Main.hs", "main.c") && same_icon("a.py", "b.PY"));

    // The whole name counts for more than its ending, and a long ending for more than a short one.
    CHECK(!same_icon("CMakeLists.txt", "a.txt") && same_icon("CMakeLists.txt", "a.cmake"));
    CHECK(!same_icon("a.blade.php", "a.php") && !same_icon("tsconfig.json", "a.json"));

    // Also in languages that few use, and in a test of any language.
    static const char *const rare[] = {"a.erl", "a.nix", "a.el", "a.f90", "a.sv", "a.proto", "a.glsl", "a.lean", "a.gleam"};

    for (size_t i = 0; i < sizeof rare / sizeof *rare; i++) {
        CHECK(!same_icon(rare[i], ""));
    }

    CHECK(!same_icon("lamp_test.go", "lamp.go") && same_icon("lamp_test.go", "a-test.go"));

    // What comes after a known name doesn't hide it.
    CHECK(same_icon("Dockerfile.dev", "Dockerfile") && same_icon("LICENSE-MIT", "LICENSE"));
    CHECK(same_icon(".env.local", ".env") && same_icon("main.c.unheard-of", "main.c") && !same_icon("license.c", "LICENSE"));

    fake_file("/project/zoo/cat.hs", "");
    fake_file("/project/odd.thing", "");
    start("/project");
    CHECK(has_icon("zoo", closed) && has_icon("odd.thing", file_icon("")));
    CHECK(listed("zoo").color == listed("odd.thing").color);
    float name = listed("zoo").x;
    click_name("zoo");
    CHECK(has_icon("zoo", open) && has_icon("cat.hs", file_icon("a.hs")) && listed("zoo").x == name);
    click(name - 10, listed("zoo").y + 1);
    CHECK(has_icon("zoo", closed) && !is_listed("cat.hs"));
    stop();
}

// The current file's row is as light as its text.
static bool is_highlighted(const char *name) {
    const Frame *frame = app_draw();
    Word word = listed(name);

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];

        if (item->x == 0 && item->width == app.left.x && item->color == theme_for(false)->background &&
            item->y <= word.y && item->y + item->height > word.y) {
            return true;
        }
    }

    return false;
}

static void test_sidebar(void) {
    static const char *const hidden[] = {".git/HEAD", ".svn/a", ".hg/a", ".jj/a", ".sl/a", ".repo/a", "CVS/a",
                                         ".DS_Store", "Thumbs.db"};
    fake_file("/project/b.txt", "bee");
    fake_file("/project/A.txt", "hey");
    fake_file("/project/.gitignore", "out");
    fake_file("/project/.env", "");
    fake_file("/project/zoo/ape/deep.txt", "deep");
    fake_file("/project/zoo/cat.txt", "cat");
    fake_file("/project/Bar/a.txt", "");
    fake_file("/project/empty/", "");
    fake_file("/other/a.txt", "far");

    for (size_t i = 0; i < sizeof hidden / sizeof *hidden; i++) {
        char path[64];
        snprintf(path, sizeof path, "/project/%s", hidden[i]);
        fake_file(path, "");
    }

    // Without a workspace it isn't there.
    start("/other/a.txt");
    CHECK(app.left.x == 0);
    app_open("/project");
    CHECK(app.left.x > 0 && !fake.start_shown && tab_count() == 0 && fake.lists == 1);

    // The folders come first and then the files, by name.
    CHECK(!is_listed("project") && strcmp(fake.title, "/project") == 0 && is_above("Bar", "empty") && is_above("empty", "zoo") && is_above("zoo", ".env"));
    CHECK(is_above(".env", ".gitignore") && is_above(".gitignore", "A.txt") && is_above("A.txt", "b.txt"));
    CHECK(!is_listed("cat.txt") && !is_listed("HEAD"));

    for (size_t i = 0; i < sizeof hidden / sizeof *hidden; i++) {
        char name[64];
        snprintf(name, sizeof name, "%.*s", (int)strcspn(hidden[i], "/"), hidden[i]);
        CHECK(!is_listed(name));
    }

    // Folders open and close, and only then are they read.
    click_name("zoo");
    CHECK(fake.lists == 2 && is_above("zoo", "ape") && is_above("ape", "cat.txt") && is_above("cat.txt", ".env"));
    CHECK(listed("ape").x > listed("zoo").x && !is_listed("deep.txt"));
    click_name("ape");
    CHECK(is_above("ape", "deep.txt") && is_above("deep.txt", "cat.txt"));
    click_name("zoo");
    CHECK(!is_listed("ape") && !is_listed("deep.txt") && !is_listed("cat.txt") && is_listed("b.txt"));
    float below = listed(".env").y;
    click_name("empty");
    CHECK(listed(".env").y == below && fake.questions == 0);
    click_name("empty");

    // A file opens in a tab of its own, or its tab comes back.
    CHECK(!is_highlighted("A.txt"));
    click_name("A.txt");
    CHECK(strcmp(current_path(), "/project/A.txt") == 0 && is_highlighted("A.txt") && !is_highlighted("b.txt"));
    click_name("b.txt");
    CHECK(tab_count() == 2 && is_highlighted("b.txt") && !is_highlighted("A.txt"));
    type("my ");
    click_name("A.txt");
    click_name("b.txt");
    CHECK(tab_count() == 2 && strcmp(fake.title, "/project") == 0 && fake.modified && holds("my bee") && fake.questions == 0);

    // Neither a file from elsewhere nor one in a closed folder has a row.
    app_open("/other/a.txt");
    CHECK(!is_highlighted("A.txt") && !is_highlighted("b.txt"));
    app_open("/project/zoo/cat.txt");
    CHECK(!is_highlighted("zoo") && !is_listed("cat.txt"));
    click_name("zoo");
    CHECK(is_highlighted("cat.txt"));

    // Clicking the empty space below does nothing.
    click(30, 590);
    CHECK(tab_count() == 4 && strcmp(current_path(), "/project/zoo/cat.txt") == 0);
    CHECK(!app_over_text(30, 100) && app_over_text(app.left.x + 50, 100));
    app_command(COMMAND_PANEL);
    click(listed("A.txt").x, listed("A.txt").y + 1);
    CHECK(strcmp(current_path(), "/project/zoo/cat.txt") == 0);

    // The same workspace again starts with a fresh list, and closing it takes the list away.
    fake_answer(DONT_SAVE);
    app_open("/project");
    CHECK(is_listed("zoo") && !is_listed("cat.txt") && tab_count() == 0);
    run_action("workspace: close");
    CHECK(app.left.x == 0 && fake.start_shown && app_draw()->count == 0);
    stop();
}

static void test_sidebar_changes(void) {
    fake_file("/project/a/one.txt", "1");
    fake_file("/project/a/b/two.txt", "2");
    fake_file("/project/c/three.txt", "3");
    fake_file("/project/z.txt", "z");
    start("/project");
    click_name("a");
    click_name("b");
    click_name("c");

    // A new file shows once it is saved.
    app_command(COMMAND_NEW);
    type("new");
    fake_choose("/project/a/new.txt");
    app_command(COMMAND_SAVE);
    CHECK(!is_listed("new.txt"));
    fake_finish_work();
    CHECK(is_above("two.txt", "new.txt") && is_above("new.txt", "one.txt") && is_highlighted("new.txt"));
    CHECK(is_listed("three.txt"));

    // What others change shows after coming back, and open folders stay open.
    app_set_active(false);
    platform_delete("/project/a/one.txt");
    platform_delete("/project/c/three.txt");
    fake_file("/project/c", "now a file");
    fake_file("/project/d/four.txt", "4");
    CHECK(is_listed("one.txt") && !is_listed("d"));
    app_set_active(true);
    CHECK(!is_listed("one.txt") && !is_listed("three.txt") && is_listed("two.txt") && is_listed("new.txt"));
    CHECK(is_above("d", "c") && !is_listed("four.txt") && is_highlighted("new.txt"));

    // A file that went away since isn't opened as a new one.
    size_t open = tab_count();
    platform_delete("/project/z.txt");
    click_name("z.txt");
    CHECK(tab_count() == open && !is_listed("z.txt") && strstr(fake.last_question, "Couldn’t open “z.txt”"));

    // One that is a folder by now isn't opened as a workspace.
    platform_delete("/project/c");
    fake_file("/project/c/three.txt", "3");
    click_name("c");
    CHECK(tab_count() == open && strcmp(workspace_folder(), "/project") == 0 && is_above("c", "d"));
    click_name("c");
    CHECK(is_listed("three.txt"));

    // Its tab still has the text of a file that is gone.
    platform_delete("/project/a/new.txt");
    app_open("/project/c/three.txt");
    click_name("new.txt");
    CHECK(strcmp(current_path(), "/project/a/new.txt") == 0 && holds("new"));

    // Folders that can't be read say so, and stay closed.
    int questions = fake.questions;
    fake.unreadable = "/project/d";
    click_name("d");
    CHECK(fake.questions == questions + 1 && strstr(fake.last_question, "“d”") && !is_listed("four.txt"));
    fake.unreadable = NULL;
    click_name("d");
    CHECK(is_listed("four.txt"));
    fake.unreadable = "/project/d";
    app_set_active(true);
    CHECK(!is_listed("four.txt") && is_listed("d") && fake.questions == questions + 1);
    platform_delete("/project/d/four.txt");
    click_name("d");
    CHECK(fake.questions == questions + 2 && !is_listed("d"));

    // The same goes for the workspace itself.
    fake.unreadable = "/project";
    app_open("/project");
    CHECK(fake.questions == questions + 3 && !is_listed("a"));
    fake.unreadable = NULL;
    app_set_active(true);
    CHECK(is_listed("a"));
    stop();
}

static void test_sidebar_links(void) {
    fake_file("/project/a.txt", "a");
    fake_link("/project/also.txt", "/project/a.txt");
    fake.loop = "/project/loop";
    start("/project");

    // A link back to the workspace can be opened again and again.
    click_name("loop");
    app_set_active(true);
    CHECK(shows("looploopa.txtalso.txta.txtalso.txt"));
    click(listed("a.txt").x + 1, listed("a.txt").y + 1);
    CHECK(strcmp(current_path(), "/project/loop/a.txt") == 0 && is_highlighted("a.txt"));

    // Two paths to one file are one tab.
    click_name("also.txt");
    CHECK(tab_count() == 1);
    stop();
}

static void test_long_sidebar(void) {
    char path[128];

    for (int i = 0; i < 100; i++) {
        snprintf(path, sizeof path, "/project/%02d.txt", i);
        fake_file(path, "x");
    }

    fake_file("/project/a name that is much longer than the sidebar is wide.txt", "");
    fake_file("/project/Ærø.txt", "");
    fake_file("/project/漢字.txt", "");
    fake_file("/project/\xFFodd.txt", "");
    start("/project");
    CHECK(is_listed("00.txt") && !is_listed("99.txt"));
    float row = listed("01.txt").y - listed("00.txt").y;
    app_mouse_move(50, 300);
    app_scroll(0, 10 * row);
    float y = listed("12.txt").y;
    CHECK(!is_listed("00.txt") && y > 0);

    // Coming back, opening a file and larger text leave it where it was.
    app_set_active(false);
    app_set_active(true);
    CHECK(listed("12.txt").y == y);
    click_name("12.txt");
    CHECK(strcmp(current_path(), "/project/12.txt") == 0 && listed("12.txt").y == y && app.left.view.scroll_y == 0);
    app_command(COMMAND_ZOOM_IN);
    CHECK(is_listed("12.txt") && !is_listed("00.txt") && listed("11.txt").y < 3 * row);
    app_command(COMMAND_ZOOM_RESET);

    // It stops at both ends. The last row is whole.
    app_mouse_move(50, 300);
    app_scroll(0, 100000);
    CHECK(is_drawn("漢") && is_drawn("Æ") && !is_listed("12.txt") && item_of("漢", 0)->y + row <= 600);
    CHECK(is_above("99.txt", "Ærø.txt") && is_drawn("…") && !shows("wide"));
    app_scroll(0, -100000);
    CHECK(listed("01.txt").y - row > 0 && is_listed("00.txt"));

    // Fewer files than before can't leave it past its end.
    app_scroll(0, 100000);

    for (int i = 0; i < 98; i++) {
        snprintf(path, sizeof path, "/project/%02d.txt", i);
        platform_delete(path);
    }

    app_set_active(true);
    CHECK(is_listed("98.txt") && is_listed("99.txt"));
    stop();
}

static void drag(float from, float to) {
    app_mouse_move(from, 300);
    app_mouse_down(from, 300, 1, false);
    app_mouse_drag(to, 300);
    app_mouse_up();
}

static void test_sidebar_width(void) {
    fake_file("/project/a name of quite some length.c", "int one;\nint two;\n");
    start("/project");
    float before = app.left.x;
    CHECK(app_over_edge(before - 1, 300) && app_over_edge(before + 1, 300) && !app_over_edge(before - 20, 300));
    CHECK(shows("…"));

    // Also without a file.
    drag(before - 2, before + 98);
    CHECK(app.left.x == before + 100 && app.left.view.width == 800 - app.left.x);
    CHECK(!shows("…") && shows("a name of quite some length.c"));
    click(30, 15);
    CHECK(tab_count() == 1 && app_cursor_box().x > app.left.x && app.left.x == before + 100);

    // The text beside it doesn't select, and works as before.
    drag(app.left.x + 1, before + 51);
    CHECK(app.left.x == before + 50 && cursor_offset() == 0);
    Box cursor = app_cursor_box();
    app_mouse_down(cursor.x + 4.5f * 13 * 0.6f, cursor.y + 1, 2, false);
    app_mouse_up();
    app_command(COMMAND_COPY);
    CHECK(strcmp(fake.clipboard, "one") == 0 && !app_over_edge(cursor.x, 300));

    // Neither side can be dragged away.
    drag(app.left.x, -100);
    CHECK(app.left.x > 50);
    drag(app.left.x, 5000);
    CHECK(app.left.x > before && app.left.view.width >= 200);

    // A narrow window takes from it for a while.
    float wide = app.left.x;
    app_resize(360, 200, 2);
    CHECK(app.left.x < before && app.left.view.width >= 200);
    app_resize(800, 600, 2);
    CHECK(app.left.x == wide);

    // It goes on into the next workspace.
    app_open("/project");
    CHECK(app.left.x == wide);

    for (int width = 1; width < 200; width += 7) {
        app_resize((float)width, 100, 2);
        CHECK(app_draw()->count > 0 && app.left.view.width >= 1 && app.left.x <= (float)width);
    }

    stop();
}

// What opens at a place in the text has to be beside the sidebar too.
static void test_beside_sidebar(void) {
    fake_file("/project/a.c", "int one;\nint two = one;\n");
    fake_file("/project/b.h", "int three;\n");
    start("/project");
    app_open("/project/a.c");
    begin_server("{\"textDocumentSync\":2,\"hoverProvider\":true,\"definitionProvider\":true,"
                 "\"completionProvider\":{}}");
    float side = app.left.x;
    Box cursor = app_cursor_box();
    float cell = 13 * 0.6f;
    float x = cursor.x + 5 * cell;
    float y = cursor.y + cursor.height / 2;
    CHECK(cursor.x > side);

    app_mouse_move(x, y);
    fake_wait(0.5);
    CHECK(say_result("textDocument/hover", "{\"contents\":\"%%%\"}") && item_of("%", 0)->x > side);
    CHECK(app_over_text(item_of("%", 0)->x, item_of("%", 0)->y + 2));
    app_mouse_move(30, 300);
    fake_wait(1);
    CHECK(!is_drawn("%"));

    // Nothing is asked about what is under the sidebar.
    app_mouse_move(30, y);
    fake_wait(1);
    CHECK(!say_result("textDocument/hover", "null"));

    app_command(COMMAND_SUGGEST);
    CHECK(say_suggestions("{\"items\":[{\"label\":\"@one\"},{\"label\":\"@two\"}]}"));
    DrawItem second = *item_of("@", 1);
    CHECK(second.x > side && !app_over_text(second.x, second.y + 1));
    click(second.x + 1, second.y + 1);
    CHECK(shows("@twoint one"));
    app_command(COMMAND_UNDO);

    app_command(COMMAND_FIND);
    type("$");
    CHECK(item_of("$", 0)->x > side && app_over_text(item_of("$", 0)->x, item_of("$", 0)->y));
    click(item_of("$", 0)->x + cell, item_of("$", 0)->y + 1);
    type("$");
    CHECK(app_input_context().length == 2 && app_key(KEY_ESCAPE, 0));

    app_follow(x, y);
    CHECK(say_result("textDocument/definition",
                     "[{\"uri\":\"file:///project/b.h\",\"range\":{\"start\":{\"line\":0,\"character\":4}}}]"));
    CHECK(shows("int three;") && app_key(KEY_ENTER, 0) && app.right.path);
    CHECK(app.right.x == side + app.left.view.width + 1 && app.right.x + app.right.view.width == 800);
    CHECK(app_cursor_box().x > app.right.x && is_highlighted("a.c") && !is_highlighted("b.h"));
    click(app.right.x + app.right.view.width / 2, 300);
    CHECK(app.side == &app.right);
    click(side + app.left.view.width / 2, 300);
    CHECK(app.side == &app.left);

    // What the sidebar opens leaves the right side when it was there.
    click_name("b.h");
    CHECK(!app.right.path && strcmp(current_path(), "/project/b.h") == 0);

    // The edge shows no cursor for text, and scrolling there moves only the list.
    app_mouse_move(30, 300);
    app_scroll(0, 1000);
    CHECK(app.left.view.scroll_y == 0 && is_listed("a.c"));
    app_mouse_move(side + 100, 300);
    app_scroll(0, 20);
    CHECK(app.left.view.scroll_y > 0);

    // Tabs that are scrolled to the side don't take its clicks.
    for (int i = 0; i < 12; i++) {
        app_command(COMMAND_NEW);
    }

    click(30, 10);
    CHECK(strcmp(current_path(), "/project/a.c") == 0);
    app_command(COMMAND_NINTH_TAB);
    app_mouse_move(side + 100, 10);
    app_scroll(-100000, 0);
    click(side + 20, 10);
    CHECK(strcmp(current_path(), "/project/a.c") == 0);
    stop();
}

static void test_panel(void) {
    start(NULL);
    CHECK(!app_key('p', MODIFIER_COMMAND) && app_draw()->count == 0);
    CHECK(app_key('p', MODIFIER_COMMAND | MODIFIER_SHIFT));
    const Frame *frame = app_draw();
    DrawItem box = frame->items[0];
    CHECK(shows("Execute") && shows("settings: open") && shows("workspace: reload"));
    CHECK(box.color == theme_for(false)->raised);
    CHECK(box.x + box.width / 2 == 400 && box.y > 0 && box.y < 100);

    // It has the keyboard, also without a document.
    type("ab");
    CHECK(app_input_context().length == 2 && shows("ab") && !shows("Execute"));
    CHECK(!shows("settings") && !shows("workspace"));
    CHECK(app_key(KEY_ENTER, 0) && app_input_context().length == 2);
    CHECK(app_cursor_box().y > box.y && app_cursor_box().y < box.y + box.height);
    CHECK(app_allows(COMMAND_SELECT_ALL) && !app_allows(COMMAND_SAVE));
    app_command(COMMAND_SELECT_ALL);
    app_command(COMMAND_COPY);
    CHECK(strcmp(fake.clipboard, "ab") == 0);
    type("SETT");
    CHECK(shows("settings: open") && !shows("workspace") && app_draw()->items[0].height < box.height);

    // Settings don't exist yet, so all that happens is that the panel closes.
    CHECK(app_key(KEY_ENTER, 0) && app_draw()->count == 0);
    app_command(COMMAND_PANEL);
    CHECK(app_key(KEY_ESCAPE, 0) && app_draw()->count == 0);
    CHECK(fake.start_shown && !fake.modified);
    stop();

    // The document stays as it is, and typing goes back to it afterwards.
    fake_file("/a.txt", "text");
    start("/a.txt");
    size_t before = app_draw()->count;
    app_command(COMMAND_PANEL);
    type("no");
    app_compose("x", 1, 1);
    CHECK(!fake.modified && app_input_context().composition->length == 1);
    app_command(COMMAND_PANEL);
    CHECK(app_input_context().length == 4 && app_draw()->count == before);
    app_command(COMMAND_PANEL);
    CHECK(app_input_context().length == 0 && app_over_text(400, 40) && !app_over_text(400, 400));
    CHECK(app_close_source() && app_input_context().length == 4 && !app_close_source());
    app_command(COMMAND_PANEL);
    app_mouse_down(400, 400, 1, false);
    app_mouse_up();
    type("my ");
    CHECK(fake.modified && app_input_context().length == 7);

    // Any other command closes it first.
    app_command(COMMAND_PANEL);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(!fake.modified && app_input_context().length == 7);
    stop();
}

static void test_reload(void) {
    fake_file("/a.txt", "one\ntwo");
    start("/a.txt");
    fake_file("/a.txt", "new\ntext");

    // The arrows select, and stop at both ends.
    app_command(COMMAND_PANEL);
    app_key(KEY_UP, 0);
    app_key(KEY_DOWN, 0);
    app_key(KEY_DOWN, 0);
    CHECK(app_key(KEY_ENTER, 0));
    CHECK(shows("new") && !shows("one") && !fake.modified && fake.questions == 0);

    // A click runs the option that is there, which is the last one here.
    fake_file("/a.txt", "newer");
    app_command(COMMAND_PANEL);
    DrawItem box = {0};
    const Frame *frame = app_draw();

    for (size_t i = 0; i < frame->count; i++) {
        box = frame->items[i].width == 585 && frame->items[i].height > box.height ? frame->items[i] : box;
    }

    float bottom = box.y + box.height - 5;
    CHECK(box.height > 0 && !app_over_text(400, bottom));
    app_mouse_down(400, bottom, 1, false);
    app_mouse_up();
    CHECK(shows("newer"));

    // Changes stay, unless they may go.
    type("my ");
    int answers[] = {CANCEL, DONT_SAVE};

    for (int i = 0; i < 2; i++) {
        app_command(COMMAND_PANEL);
        type("workspace: reload");
        fake_answer(answers[i]);
        app_key(KEY_ENTER, 0);
        CHECK(fake.modified == (i == 0) && shows("my newer") == (i == 0));
    }

    // They also stay if there is nothing to read.
    type("my ");
    platform_delete("/a.txt");
    app_command(COMMAND_PANEL);
    type("reload");
    app_key(KEY_ENTER, 0);
    CHECK(fake.modified && shows("my newer") && strstr(fake.last_question, "Couldn’t reload"));
    stop();

    // The server starts again too, and without a document nothing happens.
    fake_file("/a.c", "int a;");
    start("/a.c");
    int started = fake.programs_started;
    CHECK(started > 0);
    app_command(COMMAND_PANEL);
    type("reload");
    app_key(KEY_ENTER, 0);
    CHECK(fake.programs_started == started + 1 && fake.programs_stopped == 1);
    stop();

    start(NULL);
    app_command(COMMAND_PANEL);
    type("reload");
    app_key(KEY_ENTER, 0);
    CHECK(fake.start_shown && fake.questions == 0);

    // A window with room for one option shows the selected one.
    app_resize(400, 120, 2);
    app_command(COMMAND_PANEL);
    CHECK(shows("settings: open") && !shows("workspace: close"));
    app_key(KEY_DOWN, 0);
    CHECK(!shows("settings: open") && shows("workspace: close"));
    app_resize(400, 600, 2);
    CHECK(shows("settings: open") && shows("workspace: reload"));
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
    CHECK(strstr(fake_contents("/recovery/1"), "new old"));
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
    app_command(COMMAND_NEW);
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
    app_command(COMMAND_NEW);
    type("text");
    fake_choose(NULL);
    app_command(COMMAND_SAVE);
    CHECK(fake.modified);
    fake_choose("/new.txt");
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake_contents("/new.txt"), "text") == 0 && strcmp(current_path(), "/new.txt") == 0);

    // Save As while another save runs still asks where to save.
    type("more ");
    app_command(COMMAND_SAVE);
    fake_choose("/other.txt");
    app_command(COMMAND_SAVE_AS);
    fake_finish_work();
    CHECK(fake_contents("/other.txt") && strcmp(current_path(), "/other.txt") == 0);
    stop();
}

static void test_recovery(void) {
    fake_file("/a.txt", "saved");
    start("/a.txt");
    type("unsaved ");
    fake_wait(1.1);
    const char *recovery = fake_contents("/recovery/1");
    CHECK(recovery && strstr(recovery, "/a.txt") && strstr(recovery, "unsaved saved"));
    fake_file("/recovery/crashed", recovery);

    // Saving makes the recovery file pointless, so it goes away.
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(!fake_contents("/recovery/1"));
    app_stop();

    fake.orphans[0] = "/recovery/crashed";
    fake_answer(0);
    fake.folder = "/project";
    start("/project");
    CHECK(strcmp(workspace_folder(), "/project") == 0);
    CHECK(fake.modified && strcmp(current_path(), "/a.txt") == 0);
    CHECK(fake_contents("/recovery/crashed"));
    type("more ");
    fake_wait(1.1);
    CHECK(strstr(fake_contents("/recovery/crashed"), "more unsaved saved") && !fake_contents("/recovery/1"));

    // The file moved on after the crash, so saving over it needs a decision.
    fake_answer(0);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake_contents("/a.txt"), "more unsaved saved") == 0 && !fake_contents("/recovery/crashed"));
    app_stop();

    fake_file("/recovery/broken", "swan-recovery 1 0 0 0 0 999999\nshort");
    fake.orphans[0] = "/recovery/broken";
    start(NULL);
    CHECK(!fake.modified && fake_contents("/recovery/broken"));
    stop();
}

static void test_recovering_tabs(void) {
    fake_file("/a.txt", "a");
    fake_file("/b.txt", "b");
    fake_file("/c.txt", "c");
    start("/a.txt");
    type("my ");
    app_open("/b.txt");
    type("my ");
    fake_wait(1.1);
    CHECK(strstr(fake_contents("/recovery/1"), "my a") && strstr(fake_contents("/recovery/2"), "my b"));

    // A tab that closes takes its recovery file along, and the next one uses the place again.
    fake_answer(DONT_SAVE);
    app_close_tab();
    CHECK(!fake_contents("/recovery/2") && fake_contents("/recovery/1"));
    app_command(COMMAND_NEW);
    type("scrap");
    fake_wait(1.1);
    CHECK(strstr(fake_contents("/recovery/2"), "scrap") && fake.recoveries == 2);

    app_stop();

    // One question brings all of them back, next to the file that Swan was started with.
    int questions = fake.questions;
    fake.orphans[0] = "/recovery/1";
    fake.orphans[1] = "/recovery/2";
    fake_answer(0);
    start("/c.txt");
    CHECK(fake.questions == questions + 1 && strcmp(fake.last_question, "Restore unsaved changes to 2 files?") == 0);
    CHECK(strstr(fake.last_detail, "a.txt\nUntitled\n") && tab_count() == 3 && strcmp(current_path(), "/c.txt") == 0);
    app_open("/a.txt");
    CHECK(tab_count() == 3 && fake.modified && holds("my a"));
    fake_answer(DONT_SAVE);
    CHECK(app_may_close() && !fake_contents("/recovery/1") && !fake_contents("/recovery/2"));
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
    CHECK(strcmp(current_path(), "") == 0 && strstr(fake.last_question, "Couldn’t open"));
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
    app_command(COMMAND_NEW);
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
    app_command(COMMAND_NEW);
    fake_wait(60);
    app_set_active(false);
    app_draw();
    stop();
}

// With and without the sidebar.
static void start_somewhere(uint64_t seed) {
    fake.folder = "/";
    start(seed % 2 ? "/" : "/a.c");
    app_open("/a.c");
}

static void fuzz(uint64_t seed) {
    static const char *const typed[] = {"a", "é", "\t", "漢字", "👩‍👩‍👧", "x\ny", " ", "\xFF", "\x01", "(", "\""};
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 9;
    fake_file("/a.c", "int main(void) {\n\treturn 0;\n}\n\n漢字 👍🏽 a\r\n");
    start_somewhere(seed);

    for (int step = 0; step < 400; step++) {
        const char *text = typed[random_number(&random) % 11];
        float x = (float)(random_number(&random) % 900) - 50;
        float y = (float)(random_number(&random) % 700) - 50;
        Command command = (Command)(1 + random_number(&random) % COMMAND_ZOOM_RESET);
        bool asks = command == COMMAND_OPEN || command == COMMAND_SAVE ||
                    command == COMMAND_SAVE_AS;

        // A click can reload or close the file, which asks about unsaved changes.
        fake_answer(step % 2 ? DONT_SAVE : CANCEL);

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

        fake_forget_answers();

        if (tab_count() == 0) {
            app_open("/a.c");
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

// Files come and go while everything is clicked.
static void fuzz_sidebar(uint64_t seed) {
    static const char *const paths[] = {"/w/a/b/c.txt", "/w/a/b/d/e.txt", "/w/a/f.c", "/w/é/漢字.txt", "/w/empty/",
                                        "/w/g.txt", "/w/a", "/w/a/b", "/w/.git/x", "/w/\xFF\x01\t.txt",
                                        "/w/a very long name that goes on for much longer than anything is wide.txt"};
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 11;
    fake_file(paths[0], "c");
    fake_file(paths[2], "int f;\n");
    fake.loop = "/w/a/loop";
    fake.folder = "/w";
    start("/w");

    for (int step = 0; step < 200; step++) {
        const char *path = paths[random_number(&random) % 11];
        float x = (float)(random_number(&random) % 260) - 10;
        float y = (float)(random_number(&random) % 300) - 10;
        fake_answer(random_number(&random) % 2 ? DONT_SAVE : CANCEL);

        switch (random_number(&random) % 11) {
        case 0:
            fake_file(path, "text");
            break;
        case 1:
            platform_delete(path);
            break;
        case 2:
            fake.unreadable = random_number(&random) % 2 ? "/w/a/b" : NULL;
            break;
        case 3:
            app_set_active(random_number(&random) % 2);
            break;
        case 4:
            app_mouse_move(x, y);
            app_scroll(0, 3 * y - 400);
            break;
        case 5:
            app_resize((float)(random_number(&random) % 900 + 1), (float)(random_number(&random) % 600 + 1), 2);
            break;
        case 6:
            app_mouse_down(app.left.x + 1, y, 1, false);
            app_mouse_drag(3 * x, y);
            app_mouse_up();
            break;
        case 7:
            type("x");
            app_command((Command)(COMMAND_ZOOM_IN + random_number(&random) % 3));
            break;
        case 8:
            if (random_number(&random) % 8 == 0) {
                app_open("/w");
            } else if (current_tab()) {
                fake_choose(random_number(&random) % 2 ? path : NULL);
                app_command(COMMAND_SAVE_AS);
            }
            break;
        default:
            click(x, y);
            break;
        }

        fake_finish_work();
        fake_forget_answers();
        CHECK(strcmp(workspace_folder(), "/w") == 0 && app.left.x > 0 && app.left.x <= app.width);
        const Frame *frame = app_draw();
        CHECK(frame->count > 0 && frame->count < 200000);

        for (size_t i = 0; i < frame->count; i++) {
            const DrawItem *item = &frame->items[i];
            CHECK(isfinite(item->x) && isfinite(item->y) && isfinite(item->width) && isfinite(item->height));
            CHECK(item->text + item->text_length <= frame->text_length);
        }
    }

    stop();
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

static void check_document(const char *wanted) {
    app_command(COMMAND_SAVE);
    fake_finish_work();

    if (strcmp(fake_contents("/a.c"), wanted) != 0) {
        fprintf(stderr, "got \"%s\"\n", fake_contents("/a.c"));
        abort();
    }
}

static const char suggesting[] =
    "{\"textDocumentSync\":2,\"completionProvider\":{\"triggerCharacters\":[\".\",\"\\\"\"]}}";

static void test_suggestions(void) {
    static const char items[] = "{\"isIncomplete\":false,\"items\":[{\"label\":\"printf\",\"detail\":\"int\"},"
                                "{\"label\":\"private\"},{\"label\":\"zebra\"},"
                                "{\"label\":\"primes\",\"additionalTextEdits\":[{\"newText\":\"#use primes\\n\","
                                "\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":0,"
                                "\"character\":0}}}]}]}";
    fake_file("/a.c", "int a;\n");
    start("/a.c");
    begin_server(suggesting);
    app_command(COMMAND_DOCUMENT_END);
    type("p");
    type("r");
    CHECK(say_suggestions(items) && shows("printf int") && shows("primes") && !shows("zebra"));
    // The first answer was complete, so Swan doesn't ask again.
    type("i");
    CHECK(!say_suggestions(items) && shows("private"));
    type("v");
    CHECK(shows("private") && !shows("printf"));
    CHECK(app_key(KEY_BACKSPACE, 0) && shows("printf"));

    // Best first: primes, printf, private. Enter takes the second.
    CHECK(app_key(KEY_DOWN, 0) && app_key(KEY_ENTER, 0) && !shows("private"));
    check_document("int a;\nprintf");
    CHECK(app_key(KEY_ENTER, 0));
    check_document("int a;\nprintf\n");

    // One that needs a change elsewhere is undone in one step.
    type("p");
    CHECK(say_suggestions(items) && app_key(KEY_TAB, 0));
    check_document("#use primes\nint a;\nprintf\nprimes");
    CHECK(cursor_offset() == strlen("#use primes\nint a;\nprintf\nprimes"));
    app_command(COMMAND_UNDO);
    check_document("int a;\nprintf\np");

    // Nothing to add, so Enter is a new line.
    type("rintf");
    CHECK(say_suggestions(items) && shows("printf int") && app_key(KEY_ENTER, 0));
    check_document("int a;\nprintf\nprintf\n");

    // Escape and moving away close the list. The shortcut opens it anywhere.
    app_command(COMMAND_SUGGEST);
    CHECK(say_suggestions(items) && shows("zebra") && app_key(KEY_ESCAPE, 0) && !shows("zebra"));
    CHECK(app_key(' ', MODIFIER_CONTROL) && say_suggestions(items) && shows("zebra"));
    CHECK(app_key(KEY_LEFT, 0) && !shows("zebra"));
    app_command(COMMAND_DOCUMENT_END);

    // Not in comments or numbers.
    type("// p");
    CHECK(!say_suggestions(items));
    app_command(COMMAND_DELETE_LINE_LEFT);
    type("1");
    type("e");
    CHECK(!say_suggestions(items));
    app_command(COMMAND_DELETE_LINE_LEFT);

    // The answer may end with the quote that Swan has already added.
    type("\"");
    CHECK(say_suggestions("[{\"label\":\"file.h\\\"\",\"textEdit\":{\"newText\":\"file.h\\\"\",\"range\":{\"start\":"
                          "{\"line\":3,\"character\":1},\"end\":{\"line\":3,\"character\":1}}}}]"));
    CHECK(app_key(KEY_ENTER, 0));
    check_document("int a;\nprintf\nprintf\n\"file.h\"");

    // A click takes what it is on, and a crash leaves nothing behind.
    app_command(COMMAND_NEWLINE);
    app_command(COMMAND_SUGGEST);
    CHECK(say_suggestions(items));
    Box cursor = app_cursor_box();
    CHECK(!app_over_text(cursor.x + 5, cursor.y + 1.5f * cursor.height));
    app_mouse_down(cursor.x + 5, cursor.y + 2.5f * cursor.height, 1, false);
    app_mouse_up();
    check_document("int a;\nprintf\nprintf\n\"file.h\"\nprintf");
    app_command(COMMAND_SUGGEST);
    CHECK(say_suggestions(items) && shows("printf int") && fake_program_end() && !shows("printf int"));
    CHECK(app_key(KEY_DOWN, 0));
    stop();
}

static const char extras[] = "{\"textDocumentSync\":2,\"hoverProvider\":true,\"definitionProvider\":true}";

static void point_at(float column, float line, float *x, float *y) {
    app_command(COMMAND_DOCUMENT_START);
    Box cursor = app_cursor_box();
    *x = cursor.x + (column + 0.5f) * 13 * 0.6f;
    *y = cursor.y + (line + 0.5f) * cursor.height;
}

static void test_information(void) {
    static const char answer[] = "{\"contents\":\"int one\"}";
    fake_file("/a.c", "int a = one;\n");
    start("/a.c");
    begin_server(extras);
    float x;
    float y;
    point_at(9, 0, &x, &y);
    app_mouse_move(x, y);
    fake_wait(0.5);
    CHECK(say_result("textDocument/hover", answer) && shows("intone"));
    app_mouse_move(x + 7, y);
    CHECK(shows("intone"));

    // The popup stays while the mouse is on it, or outside for just a moment.
    float height = app_cursor_box().height;
    app_mouse_move(x, y + 2.5f * height);
    fake_wait(1);
    CHECK(shows("intone") && app_over_text(x, y + 2.5f * height));
    app_mouse_down(x, y + 2.5f * height, 1, false);
    app_mouse_up();
    CHECK(shows("intone") && cursor_offset() == 0);
    app_mouse_move(x - 26, y);
    fake_wait(0.2);
    app_mouse_move(x, y);
    fake_wait(0.2);
    CHECK(shows("intone"));
    app_mouse_move(x - 26, y);
    fake_wait(0.35);
    CHECK(!shows("intone"));

    // A long one can be scrolled, but not past its end.
    app_mouse_move(x, y);
    fake_wait(0.5);
    CHECK(say_result("textDocument/hover", "{\"contents\":{\"kind\":\"plaintext\",\"value\":\"first\\n2\\n3\\n4\\n5\\n6\\n7\\n8\\n9\\n10\\n11\\n12\\n13\\n14"
                                           "\\n15\\n16\\n17\\nlast\"}}"));
    CHECK(shows("first") && !shows("last"));
    app_mouse_move(x, y + 3 * height);
    app_scroll(0, 1000);
    CHECK(!shows("first") && shows("last"));
    app_scroll(0, -1000);
    CHECK(shows("first") && app_key(KEY_ESCAPE, 0) && !shows("first"));
    fake_wait(0.5);

    // An answer that comes after the mouse has left isn't shown.
    app_mouse_move(x, y);
    fake_wait(0.5);
    app_mouse_move(x, y + 100);
    CHECK(say_result("textDocument/hover", answer) && !shows("intone"));

    // What is wrong comes first.
    const SaidProblem problems[] = {{0, 8, 11, 1, "unknown"}, {0}};
    say_problems("file:///a.c", 1, problems);
    app_mouse_move(x, y);
    fake_wait(0.5);
    CHECK(shows("unknown") && say_result("textDocument/hover", answer) && shows("unknownintone"));
    CHECK(app_key(KEY_ESCAPE, 0) && !shows("unknownintone"));

    // With the keyboard, also right after a word, and always with an answer.
    app_command(COMMAND_LINE_END);
    app_command(COMMAND_LEFT);
    CHECK(app_key('i', MODIFIER_COMMAND) && say_result("textDocument/hover", answer) && shows("intone"));
    app_command(COMMAND_DOCUMENT_START);
    CHECK(app_key('i', MODIFIER_COMMAND) && say_result("textDocument/hover", "null") && shows("No information found."));
    stop();
}

static void test_information_nearby(void) {
    // Popups open below near the top and above near the bottom, and the next line is free on both sides.
    static const int lines[] = {3, 25};

    for (size_t i = 0; i < 2; i++) {
        char text[1024] = "";

        for (int line = 0; line < 28; line++) {
            strcat(text, "int one = 1;\n");
        }

        fake_file("/a.c", text);
        start("/a.c");
        begin_server(extras);
        float x;
        float y;
        point_at(5, (float)lines[i], &x, &y);
        float height = app_cursor_box().height;
        float next = i == 0 ? y + height : y - height;
        float popup = i == 0 ? y + 2.5f * height : y - 2.5f * height;
        static const char first[] = "{\"contents\":\"first word\"}";
        app_mouse_move(x, y);
        fake_wait(0.5);
        CHECK(say_result("textDocument/hover", first) && shows("first word"));

        // Between the two it stays, also on a space or on a word without information.
        float space = x + 2 * 13 * 0.6f;
        app_mouse_move(space, next);
        fake_wait(1);
        CHECK(!say_result("textDocument/hover", "null") && shows("first word"));
        app_mouse_move(x, next);
        fake_wait(1);
        CHECK(shows("first word") && say_result("textDocument/hover", "null") && shows("first word"));
        app_mouse_move(x, popup);
        fake_wait(1);
        CHECK(shows("first word") && app_over_text(x, popup));

        // An answer that comes after the mouse has gone on to the popup isn't shown.
        app_mouse_move(x, next);
        fake_wait(0.5);
        app_mouse_move(x, popup);
        CHECK(say_result("textDocument/hover", "{\"contents\":\"next word\"}") && shows("first word"));

        app_mouse_move(x, next);
        fake_wait(0.5);
        CHECK(say_result("textDocument/hover", "{\"contents\":\"next word\"}"));
        CHECK(shows("next word") && !shows("first word"));

        // And back again, from the other direction.
        app_mouse_move(x, y);
        fake_wait(1);
        CHECK(say_result("textDocument/hover", first) && shows("first word"));
        stop();
    }
}

static void answer_definition(const char *path, int line, int character) {
    char answer[256];
    snprintf(answer, sizeof answer, "[{\"uri\":\"file://%s\",\"range\":{\"start\":{\"line\":%d,\"character\":%d}}}]", path,
             line, character);
    CHECK(say_result("textDocument/definition", answer));
}

static bool right_is_open(void) {
    return app.right.path;
}

static bool on_right(void) {
    return app_cursor_box().x > 400;
}

// Another file shows in a preview first.
static void open_definition(const char *path, int line, int character) {
    answer_definition(path, line, character);
    CHECK(shows(strrchr(path, '/') + 1) && app_key(KEY_ENTER, 0) && right_is_open());
}

static void test_definition(void) {
    fake_file("/a.c", "int one;\nint a = one;\n");
    fake_file("/b.h", "\n\nint two;\n");
    fake_file("/c.h", "int three;\n");
    start("/a.c");
    app_resize(800, 600, 2);
    CHECK(app_key(KEY_F12, 0) && shows("No definition found."));
    begin_server(extras);
    CHECK(!app_close_source() && app_key(KEY_RIGHT, MODIFIER_COMMAND | MODIFIER_OPTION) && !on_right());
    float x;
    float y;
    point_at(7, 0, &x, &y);
    type("//");
    app_follow(x, y);
    open_definition("/b.h", 2, 4);
    // The file on the left stays as it is, without a question.
    CHECK(strcmp(current_path(), "/a.c") == 0 && fake.modified && fake.programs_started == 1);
    CHECK(on_right() && cursor_offset() == 6 && shows("int two") && shows("//int one") && right_is_open());

    // Nothing changes it.
    type("x");
    app_compose("x", 1, 1);
    static const Command edits[] = {COMMAND_NEWLINE, COMMAND_LINE_BELOW, COMMAND_LINE_ABOVE, COMMAND_TAB, COMMAND_INDENT,
                                    COMMAND_OUTDENT, COMMAND_DELETE_LEFT, COMMAND_DELETE_RIGHT, COMMAND_DELETE_WORD_LEFT,
                                    COMMAND_DELETE_WORD_RIGHT, COMMAND_DELETE_LINE_LEFT, COMMAND_DELETE_LINE_RIGHT,
                                    COMMAND_DELETE_LINE, COMMAND_MOVE_LINE_UP, COMMAND_MOVE_LINE_DOWN,
                                    COMMAND_COPY_LINE_UP, COMMAND_COPY_LINE_DOWN, COMMAND_UNDO, COMMAND_REDO, COMMAND_CUT,
                                    COMMAND_PASTE, COMMAND_SUGGEST};

    for (size_t i = 0; i < sizeof edits / sizeof *edits; i++) {
        app_command(edits[i]);
        CHECK(cursor_offset() == 6 && app_input_context().composition->length == 0);
    }

    InputContext context = app_input_context();
    CHECK(context.length - context.selection_start >= 4 && memcmp(context.text + context.selection_start, "two;", 4) == 0);

    // Another definition opens in the same place, and the way back ends on the left.
    CHECK(app_key(KEY_F12, 0));
    open_definition("/c.h", 0, 4);
    CHECK(shows("int three") && !shows("int two") && cursor_offset() == 4);
    CHECK(app_key('-', MODIFIER_CONTROL) && shows("int two") && cursor_offset() == 6 && on_right());
    CHECK(app_key('-', MODIFIER_CONTROL) && shows("int two") && !on_right() && cursor_offset() == 7);
    type("y");
    CHECK(shows("//int oyne"));

    CHECK(app_key(KEY_RIGHT, MODIFIER_COMMAND | MODIFIER_OPTION) && on_right());
    CHECK(app_key(KEY_LEFT, MODIFIER_COMMAND | MODIFIER_OPTION) && !on_right() && !app_close_source());
    CHECK(app_key(KEY_RIGHT, MODIFIER_COMMAND | MODIFIER_OPTION) && app_close_source() && !on_right());
    CHECK(!shows("int two") && !app_close_source() && fake.programs_stopped == 0);

    // What can't be opened says why.
    app_command(COMMAND_DEFINE);
    answer_definition("/missing.h", 0, 0);
    CHECK(shows("/missing.h") && !on_right() && !right_is_open());
    CHECK(app_key(KEY_F12, 0) && say_result("textDocument/definition", "null") && shows("No definition found."));
    stop();
}

static void test_same_file(void) {
    char text[4000] = "";

    for (int i = 0; i < 200; i++) {
        snprintf(text + strlen(text), sizeof text - strlen(text), "int n%d;\n", i);
    }

    fake_file("/a.c", text);
    fake_file("/b.h", "int two;\nint more;\n");
    fake_link("/private/a.c", "/a.c");
    start("/a.c");
    app_resize(800, 600, 2);
    begin_server(extras);

    // A definition in the open file only moves the cursor. Servers follow links.
    app_command(COMMAND_RIGHT);
    app_command(COMMAND_DEFINE);
    answer_definition("/private/a.c", 150, 4);
    CHECK(!on_right() && !right_is_open() && shows("n150") && !shows("int n0;"));
    size_t offset = cursor_offset();
    CHECK(app_key('-', MODIFIER_CONTROL) && cursor_offset() == 1 && shows("int n0;"));
    CHECK(app_key('-', MODIFIER_CONTROL) && cursor_offset() == 1);

    // The same goes for the file on the right, and from there back to the one on the left.
    app_command(COMMAND_DEFINE);
    open_definition("/b.h", 0, 4);
    app_command(COMMAND_DEFINE);
    answer_definition("/b.h", 1, 4);
    CHECK(on_right() && cursor_offset() == 13);
    app_command(COMMAND_DEFINE);
    answer_definition("/a.c", 150, 4);
    CHECK(!on_right() && cursor_offset() == offset && shows("int two") && right_is_open());
    CHECK(app_key('-', MODIFIER_CONTROL) && on_right() && cursor_offset() == 13);

    // Closing the right side forgets only the places there.
    CHECK(app_close_source() && app_key('-', MODIFIER_CONTROL) && cursor_offset() == 1 && !shows("int two"));

    // Opening the same file on the left closes the right side.
    app_command(COMMAND_DEFINE);
    open_definition("/b.h", 0, 4);
    CHECK(right_is_open());
    app_open("/b.h");
    CHECK(!on_right() && !right_is_open() && shows("int two"));
    CHECK(app_key('-', MODIFIER_CONTROL) && shows("int two") && !right_is_open());

    // A file on the right that changes on the disk is read again.
    app_command(COMMAND_DEFINE);
    open_definition("/a.c", 150, 4);
    fake_file("/a.c", "int changed;\n");
    app_set_active(true);
    CHECK(shows("int changed") && right_is_open());
    stop();
}

static void test_preview(void) {
    char text[4000] = "typedef struct {\n    int width;\n} Size;\n\n";

    for (int i = 0; i < 100; i++) {
        snprintf(text + strlen(text), sizeof text - strlen(text), "int n%d;\n", i);
    }

    fake_file("/a.c", "\n\n\nSize one;\nint two;\n");
    fake_file("/shapes/size.h", text);
    start("/a.c");
    app_resize(800, 600, 2);
    begin_server(extras);
    float x;
    float y;
    point_at(1, 3, &x, &y);
    app_follow(x, y);
    answer_definition("/shapes/size.h", 2, 2);

    // What comes before the name is part of it, and nothing on the left moves.
    CHECK(shows("typedef struct") && shows("int width") && shows("size.h") && !shows("/shapes") && !right_is_open());
    CHECK(!on_right() && cursor_offset() == 0 && shows("Size one") && !shows("n40;"));

    // It scrolls by whole lines and stays inside its box.
    float height = app_cursor_box().height;
    app_mouse_move(x, y + 5 * height);
    CHECK(!app_over_text(x, y + 5 * height));
    app_scroll(0, 38 * height);
    CHECK(shows("n40;") && !shows("typedef struct"));
    CHECK(app_key(KEY_UP, 0) && app_key(KEY_PAGE_DOWN, 0) && !shows("n34;") && app_key(KEY_PAGE_UP, 0) && shows("n34;"));
    CHECK(cursor_offset() == 0);
    app_mouse_down(x, y + 5 * height, 1, false);
    app_mouse_up();
    CHECK(shows("size.h") && cursor_offset() == 0);

    // Escape, Close, typing and a click elsewhere close it.
    CHECK(app_key(KEY_ESCAPE, 0) && !shows("size.h") && !app_close_source());
    app_mouse_down(x, y, 1, false);
    app_mouse_up();
    app_command(COMMAND_DEFINE);
    answer_definition("/shapes/size.h", 2, 2);
    CHECK(app_close_source() && !shows("size.h"));
    app_command(COMMAND_DEFINE);
    answer_definition("/shapes/size.h", 2, 2);
    type("x");
    CHECK(!shows("size.h") && fake.modified && shows("Sxize one"));
    app_command(COMMAND_DEFINE);
    answer_definition("/shapes/size.h", 2, 2);
    app_mouse_down(x, y, 1, false);
    app_mouse_up();
    CHECK(!shows("size.h"));

    // Its file name opens it at the definition, also after scrolling.
    app_follow(x, y);
    answer_definition("/shapes/size.h", 2, 2);
    CHECK(app_key(KEY_PAGE_DOWN, 0));
    app_mouse_down(x, y + 1.3f * height, 1, false);
    app_mouse_up();
    CHECK(on_right() && right_is_open() && shows("typedef struct") && shows("size.h") && !shows("/shapes"));
    CHECK(cursor_offset() == 34 && app_key('-', MODIFIER_CONTROL) && !on_right());

    // There it needs no preview.
    app_command(COMMAND_DEFINE);
    answer_definition("/shapes/size.h", 1, 8);
    CHECK(on_right() && cursor_offset() == 25);
    CHECK(app_close_source() && !on_right());

    // Every size of the window leaves it inside.
    for (int size = 60; size <= 600; size += 20) {
        app_resize((float)size * 1.5f, (float)size, 2);
        app_command(COMMAND_DEFINE);
        answer_definition("/shapes/size.h", 2, 2);
        size_t open = app_draw()->count;
        CHECK(app_key(KEY_ESCAPE, 0) && app_draw()->count != open);
    }

    stop();
}

static size_t highlights(void) {
    const Frame *frame = app_draw();
    size_t count = 0;

    for (size_t i = 0; i < frame->count; i++) {
        count += frame->items[i].text_length == 0 && frame->items[i].color == theme_for(false)->selection;
    }

    return count;
}

static void test_marks(void) {
    fake_file("/a.c", "int one;\nint two = one;\nint three = four;\n");
    fake_file("/b.h", "\nint four;\nint five = four;\n");
    start("/a.c");
    app_resize(800, 600, 2);
    app_set_dark(false);
    begin_server(extras);
    float x;
    float y;
    float cell = 13 * 0.6f;
    point_at(0, 0, &x, &y);
    float height = app_cursor_box().height;

    // Both names are marked, also while scrolling, but not selected.
    app_follow(x + 11 * cell, y + height);
    answer_definition("/a.c", 0, 4);
    InputContext context = app_input_context();
    CHECK(highlights() == 2 && context.selection_start == context.selection_end);
    app_mouse_up();
    app_scroll(0, 5);
    app_scroll(0, -5);
    CHECK(highlights() == 2 && app_key(KEY_RIGHT, 0) && highlights() == 0);
    app_follow(x + 11 * cell, y + height);
    answer_definition("/a.c", 0, 4);
    type("x");
    CHECK(highlights() == 0 && app_key('z', MODIFIER_COMMAND));
    app_follow(x + 11 * cell, y + height);
    answer_definition("/a.c", 0, 4);
    app_mouse_down(x, y, 1, false);
    app_mouse_up();
    CHECK(highlights() == 0);

    // So are they in a preview, and on both sides.
    app_follow(x + 13 * cell, y + 2 * height);
    answer_definition("/b.h", 1, 4);
    CHECK(highlights() == 2 && app_key(KEY_ESCAPE, 0) && highlights() == 0);
    app_follow(x + 13 * cell, y + 2 * height);
    open_definition("/b.h", 1, 4);
    CHECK(highlights() == 2 && app_close_source() && highlights() == 0);
    stop();
}

static void test_nowhere_to_go(void) {
    fake_file("/a.c", "int one = sizeof(int);\n\nstatic int two;\n");
    start("/a.c");
    app_resize(800, 600, 2);
    begin_server(extras);
    float x;
    float y;
    float cell = 13 * 0.6f;
    point_at(0, 0, &x, &y);
    float height = app_cursor_box().height;
    app_command(COMMAND_DOWN);

    // Without a definition, only a note shows, and it is at the word.
    app_follow(x + 12 * cell, y);
    CHECK(say_result("textDocument/definition", "null") && shows("No definition found.") && cursor_offset() == 23);
    const DrawItem *letter = item_of("N", 0);
    CHECK(fabsf(letter->x - (x + 11.5f * cell)) < 1 && letter->y > y + 1.5f * height && letter->y < y + 3 * height);

    // Neither a sign, a space nor the end of a line is a word.
    static const int columns[] = {3, 8, 16, 40};

    for (size_t i = 0; i < 4; i++) {
        app_follow(x + (float)columns[i] * cell, y);
        CHECK(!say_result("textDocument/definition", "null") && cursor_offset() == 23);
        CHECK(!shows("No definition found."));
    }

    // The same goes for a name at its own definition, and for a keyword before it.
    app_follow(x + 5 * cell, y);
    answer_definition("/a.c", 0, 4);
    CHECK(shows("This is the definition.") && cursor_offset() == 23);
    app_follow(x + 2 * cell, y + 2 * height);
    answer_definition("/a.c", 2, 11);
    CHECK(shows("This is the definition.") && cursor_offset() == 23);
    CHECK(app_key('-', MODIFIER_CONTROL) && cursor_offset() == 23);

    // Clicking brings no information, however often, until the mouse has been somewhere else.
    CHECK(app_key(KEY_ESCAPE, 0));
    static const char information[] = "{\"contents\":\"int one\"}";
    app_mouse_move(x + 5 * cell, y);
    fake_wait(0.2);

    for (int i = 0; i < 3; i++) {
        app_follow(x + 5 * cell, y);
        answer_definition("/a.c", 2, 11);
        app_mouse_up();
        app_mouse_move(x + 5 * cell + (float)i, y);
        fake_wait(0.3);
    }

    fake_wait(1);
    CHECK(!say_result("textDocument/hover", information) && cursor_offset() == 35);
    app_mouse_move(x + 5 * cell, y + 5 * height);
    app_mouse_move(x + 5 * cell, y);
    fake_wait(1);
    CHECK(say_result("textDocument/hover", information) && shows("int one"));
    app_mouse_down(x + 5 * cell, y, 1, false);
    app_mouse_up();
    app_mouse_move(x + 6 * cell, y);
    fake_wait(1);
    CHECK(!say_result("textDocument/hover", information));

    // Back goes to the word that was clicked.
    app_follow(x + 5 * cell, y);
    answer_definition("/a.c", 2, 11);
    CHECK(cursor_offset() == 35 && app_key('-', MODIFIER_CONTROL) && cursor_offset() == 5);
    stop();
}

static void test_right_side(void) {
    fake_file("/a.c", "int one;\n");
    fake_file("/b.h", "int two;\nint two_more;\n");
    start("/a.c");
    app_resize(800, 600, 2);
    begin_server(extras);
    app_command(COMMAND_DEFINE);
    open_definition("/b.h", 1, 4);

    // The mouse, information, problems and Find work there too.
    float x;
    float y;
    point_at(5, 0, &x, &y);
    app_mouse_down(x, y, 2, false);
    app_mouse_up();
    InputContext context = app_input_context();
    CHECK(context.selection_start == 4 && context.selection_end == 7);
    CHECK(app_key('f', MODIFIER_COMMAND) && app_key('g', MODIFIER_COMMAND) && app_cursor_box().x > 400);
    type("one");
    CHECK(shows("results"));
    CHECK(app_key(KEY_LEFT, MODIFIER_COMMAND | MODIFIER_OPTION) && !shows("results"));
    app_mouse_move(x, y + 100);
    app_mouse_move(x, y);
    fake_wait(0.5);
    CHECK(say_result("textDocument/hover", "{\"contents\":\"about two\"}") && shows("about two") && !on_right());
    app_mouse_move(20, y);
    fake_wait(1);
    CHECK(!shows("about two"));
    const SaidProblem problems[] = {{0, 4, 7, 1, "two is wrong"}, {0}};
    say_problems("file:///b.h", 1, problems);
    CHECK(app_key(KEY_RIGHT, MODIFIER_COMMAND | MODIFIER_OPTION) && app_key(KEY_F8, 0));
    CHECK(cursor_offset() == 4 && shows("two is wrong"));

    // A click goes to its side, also on the header.
    app_mouse_down(100, 200, 1, false);
    app_mouse_up();
    CHECK(!on_right());
    app_mouse_down(500, app.left.y + 4, 1, false);
    app_mouse_up();
    CHECK(on_right() && !app_over_text(500, app.left.y + 4) && app_over_text(500, 200));
    app_resize(360, 200, 2);
    CHECK(shows("b.h"));
    app_command(COMMAND_ZOOM_IN);
    CHECK(app_close_source());

    // The server hears about both files again after a crash.
    app_command(COMMAND_DEFINE);
    open_definition("/b.h", 0, 4);
    CHECK(fake_program_end());
    begin_server(extras);
    CHECK(app_key('i', MODIFIER_COMMAND) && say_result("textDocument/hover", "{\"contents\":\"back\"}") && shows("back"));
    stop();
}

static bool server_runs(void) {
    return fake_program_write("", 0);
}

// What the server was told last about the text of a file. It has to ask for full texts.
static void check_told(const char *uri, const char *wanted) {
    Sent sent = take_sent();
    const char *text = NULL;

    for (size_t i = 0; i < sent.count; i++) {
        yyjson_val *message = sent_at(&sent, i);
        yyjson_val *parameters = yyjson_obj_get(message, "params");
        yyjson_val *document = yyjson_obj_get(parameters, "textDocument");

        if (!yyjson_equals_str(yyjson_obj_get(document, "uri"), uri)) {
            continue;
        }

        if (is_call(message, "textDocument/didOpen")) {
            CHECK(!text);
            text = yyjson_get_str(yyjson_obj_get(document, "text"));
        } else if (is_call(message, "textDocument/didChange")) {
            text = yyjson_get_str(yyjson_obj_get(yyjson_arr_get_first(yyjson_obj_get(parameters, "contentChanges")), "text"));
        } else if (is_call(message, "textDocument/didClose")) {
            text = NULL;
        }
    }

    CHECK(text && strcmp(text, wanted) == 0);
    free_sent(&sent);
}

static void test_server_across_tabs(void) {
    static const char abilities[] = "{\"textDocumentSync\":{\"change\":1,\"save\":true},\"hoverProvider\":true,"
                                    "\"definitionProvider\":true,\"completionProvider\":{\"triggerCharacters\":[\".\"]}}";
    const SaidProblem problems[] = {{0, 4, 7, 1, "it is wrong"}, {0}};
    fake_file("/a.c", "int one;\n");
    fake_file("/n.txt", "some words\n");
    start("/a.c");
    begin_server(abilities);
    check_told("file:///a.c", "int one;\n");
    say_problems("file:///a.c", 1, problems);
    CHECK(shows("it is wrong"));

    // Another tab gets nothing from the server, also not from an answer that comes late.
    CHECK(app_key('i', MODIFIER_COMMAND));
    app_open("/n.txt");
    CHECK(fake.programs_started == 1 && fake.programs_stopped == 0);
    CHECK(say_result("textDocument/hover", "{\"contents\":\"late\"}"));
    say_problems("file:///a.c", 1, problems);
    CHECK(!shows("it is wrong") && !shows("late"));
    CHECK(app_key(KEY_F8, 0) && cursor_offset() == 0);
    CHECK(app_key('i', MODIFIER_COMMAND) && shows("No information found."));
    CHECK(app_key(KEY_F12, 0) && shows("No definition found."));
    type("a");
    type(".");
    app_command(COMMAND_SUGGEST);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    app_command(COMMAND_NEW);
    type("a.");
    app_command(COMMAND_UNDO);
    CHECK(app_key('i', MODIFIER_COMMAND) && shows("No information found."));
    Sent sent = take_sent();
    CHECK(sent.count == 0);

    // It gets the text as it is by then, whether that changed on the disk or in Swan.
    fake_file("/a.c", "int changed;\n");
    app_open("/a.c");
    check_told("file:///a.c", "int changed;\n");
    type("my ");
    app_open("/n.txt");
    app_open("/a.c");
    check_told("file:///a.c", "my int changed;\n");
    CHECK(app_key('i', MODIFIER_COMMAND) && say_result("textDocument/hover", "{\"contents\":\"again\"}") && shows("again"));
    CHECK(fake.programs_started == 1 && fake.programs_stopped == 0);

    // It stops with the last tab that needs it, also if that isn't the current one.
    fake_answer(SAVE);
    CHECK(app_close_tab() && tab_count() == 3);
    app_open("/n.txt");
    CHECK(server_runs());
    fake_finish_work();
    CHECK(tab_count() == 2 && strcmp(current_path(), "/n.txt") == 0 && fake.programs_stopped == 1 && !server_runs());
    app_open("/a.c");
    CHECK(fake.programs_started == 2 && app_close_tab() && fake.programs_stopped == 2 && tab_count() == 2);
    stop();

    // A file that is saved as another kind doesn't need it any more.
    fake_file("/a.c", "a");
    fake_file("/n.txt", "n");
    start("/n.txt");
    app_open("/a.c");
    fake_choose("/b.txt");
    app_command(COMMAND_SAVE_AS);
    fake_finish_work();
    CHECK(fake.programs_started == 1 && fake.programs_stopped == 1);
    stop();
}

static void test_stopping_server(void) {
    // Closing or changing the workspace and quitting leave nothing behind while no tab shows the server's file.
    fake.folder = "/project";
    fake_file("/project/a.c", "a");
    fake_file("/n.txt", "n");
    start("/project");

    for (int i = 0; i < 2; i++) {
        app_open("/project/a.c");
        app_open("/n.txt");
        CHECK(fake.programs_started == i + 1 && fake.programs_stopped == i && server_runs());

        if (i == 0) {
            app_open("/project");
        } else {
            run_action("workspace: close");
        }

        CHECK(fake.programs_stopped == i + 1 && !server_runs());
    }

    app_open("/project/a.c");
    app_open("/n.txt");
    CHECK(server_runs());
    app_stop();
    CHECK(fake.programs_started == 3 && fake.programs_stopped == 3 && !server_runs());
    fake_reset();

    // Another project replaces it as before, and only a tab of the same project keeps it.
    fake_file("/one/.clangd", "");
    fake_file("/two/.clangd", "");
    fake_file("/one/a.c", "a");
    fake_file("/two/b.c", "b");
    fake_file("/n.txt", "n");
    start("/n.txt");
    app_open("/one/a.c");
    app_open("/n.txt");
    app_open("/two/b.c");
    CHECK(fake.programs_started == 2 && fake.programs_stopped == 1 && strcmp(fake.program_folder, "/two") == 0);
    app_open("/one/a.c");
    CHECK(fake.programs_started == 3 && fake.programs_stopped == 2 && strcmp(fake.program_folder, "/one") == 0);
    CHECK(app_close_tab() && strcmp(current_path(), "/two/b.c") == 0 && fake.programs_started == 4);
    app_open("/n.txt");
    CHECK(server_runs());
    app_open("/two/b.c");
    CHECK(fake.programs_started == 4 && app_close_tab() && strcmp(current_path(), "/n.txt") == 0);
    CHECK(fake.programs_stopped == 4 && !server_runs());
    stop();

    // Reloading a file without one leaves it alone.
    fake_file("/a.c", "a");
    fake_file("/n.txt", "n");
    start("/a.c");
    app_open("/n.txt");
    run_action("workspace: reload");
    app_open("/a.c");
    CHECK(fake.programs_started == 1 && fake.programs_stopped == 0 && server_runs());
    run_action("workspace: reload");
    CHECK(fake.programs_started == 2 && fake.programs_stopped == 1 && server_runs());

    // A crash while another tab is current counts like any other.
    app_open("/n.txt");
    CHECK(fake_program_end() && fake.programs_started == 3);
    begin_server("{\"textDocumentSync\":1}");
    Sent sent = take_sent();
    CHECK(sent.count == 1 && is_call(sent_at(&sent, 0), "initialized"));
    free_sent(&sent);
    app_open("/a.c");
    check_told("file:///a.c", "a");
    CHECK(fake_program_end() && fake.programs_started == 4);
    CHECK(fake_program_end() && fake.programs_started == 4 && !server_runs());
    app_open("/n.txt");
    CHECK(!server_runs());
    app_open("/a.c");
    CHECK(fake.programs_started == 5 && server_runs());
    stop();
}

static void test_right_side_across_tabs(void) {
    static const char about[] = "{\"contents\":\"about it\"}";
    const SaidProblem problems[] = {{0, 4, 7, 1, "it is wrong"}, {0}};
    fake_file("/a.c", "int one;\n");
    fake_file("/b.h", "int two;\n");
    fake_file("/c.h", "int three;\n");
    fake_file("/n.txt", "words\n");
    start("/a.c");
    begin_server("{\"textDocumentSync\":1,\"hoverProvider\":true,\"definitionProvider\":true}");
    app_command(COMMAND_DEFINE);
    open_definition("/b.h", 0, 4);

    // The right side keeps the server while the left side has none.
    app_open("/n.txt");
    check_told("file:///b.h", "int two;\n");
    CHECK(right_is_open() && shows("int two") && shows("words") && !on_right());
    CHECK(app_key('i', MODIFIER_COMMAND) && shows("No information found."));
    CHECK(app_key(KEY_RIGHT, MODIFIER_COMMAND | MODIFIER_OPTION) && on_right());
    CHECK(app_key('i', MODIFIER_COMMAND) && say_result("textDocument/hover", about) && shows("about it"));
    say_problems("file:///b.h", 2, problems);
    CHECK(app_key(KEY_F8, 0) && cursor_offset() == 4 && shows("it is wrong"));
    fake_file("/b.h", "int more;\n");
    app_set_active(true);
    check_told("file:///b.h", "int more;\n");
    CHECK(app_key(KEY_F12, 0));
    open_definition("/c.h", 0, 4);
    check_told("file:///c.h", "int three;\n");

    // It hears about that file again after a crash too.
    CHECK(fake_program_end());
    begin_server(extras);
    check_told("file:///c.h", "int three;\n");
    CHECK(app_key('i', MODIFIER_COMMAND) && say_result("textDocument/hover", about) && shows("about it"));

    // Closing it changes nothing for the other tab.
    CHECK(app_close_source() && !right_is_open() && server_runs());
    app_open("/a.c");
    CHECK(app_key('i', MODIFIER_COMMAND) && say_result("textDocument/hover", about) && fake.programs_stopped == 0);

    // Once the right side is the only one that needs the server, it stops with it.
    app_command(COMMAND_DEFINE);
    open_definition("/b.h", 0, 4);
    app_open("/a.c");
    CHECK(app_close_tab() && strcmp(current_path(), "/n.txt") == 0 && right_is_open() && server_runs());
    CHECK(app_key(KEY_RIGHT, MODIFIER_COMMAND | MODIFIER_OPTION) && app_key('i', MODIFIER_COMMAND));
    CHECK(say_result("textDocument/hover", about) && shows("about it"));
    CHECK(app_close_source() && !server_runs() && fake.programs_stopped == 1);

    // So does the last tab, which closes the right side.
    app_open("/a.c");
    begin_server(extras);
    app_command(COMMAND_DEFINE);
    open_definition("/b.h", 0, 4);
    app_open("/a.c");
    CHECK(app_close_tab() && server_runs() && app_close_tab() && !right_is_open() && !server_runs());
    stop();
}

// Shows an answer under the word at 9, 0 of /a.c, whose popup begins at the given place.
static void open_answer(const char *result, float *left, float *top) {
    float x;
    float y;
    point_at(9, 0, &x, &y);
    app_mouse_move(x, y + 400);
    app_key(KEY_ESCAPE, 0);
    app_mouse_move(x, y);
    fake_wait(0.5);
    CHECK(say_result("textDocument/hover", result));
    const Frame *frame = app_draw();
    const DrawItem *box = NULL;

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];
        bool is_popup = item->text_length == 0 && item->color == theme_for(false)->raised && item->height > 20 &&
                        item->width > 20 && item->width < 700;
        box = is_popup ? item : box;
    }

    CHECK(box);
    *left = box->x + 12;
    *top = box->y + 8;
}

static bool copies(const char *wanted) {
    app_command(COMMAND_COPY);
    bool same = fake.clipboard_length == strlen(wanted) && memcmp(fake.clipboard, wanted, strlen(wanted)) == 0;

    if (!same) {
        fprintf(stderr, "%.*s\n--- should be\n%s\n", (int)fake.clipboard_length, fake.clipboard, wanted);
    }

    return same;
}

// The text of a popup is all that can be selected in it.
static void check_answer(const char *markdown, const char *wanted) {
    char result[2048];
    float left;
    float top;
    snprintf(result, sizeof result, "{\"contents\":{\"kind\":\"markdown\",\"value\":\"%s\"}}", markdown);
    open_answer(result, &left, &top);
    app_mouse_down(left - 5, top + 2, 1, false);
    app_mouse_drag(left + 700, top + 500);
    fake_wait(2);
    app_mouse_up();
    CHECK(copies(wanted));
}

static const char function_answer[] =
    "### function `Zone`  \\nprovided by `\\\"q.h\\\"`  \\n\\n---\\n→ `bool`  \\nParameters:  \\n- `const char * path`\\n"
    "- `size_t offset (aka unsigned long)`\\n\\nSays \\\\*so\\\\* with `b`.  \\nTwice.\\n\\n---\\n"
    "```cpp\\nbool Zone(const char *path,\\n\\n          size_t offset)\\n```";

static void test_markdown(void) {
    fake_file("/a.c", "int a = one;\n");
    start("/a.c");
    begin_server(extras);
    check_answer(function_answer, "function Zone\nprovided by \"q.h\"\n\nbool Zone(const char *path,\n\n          size_t offset)\n\n"
                                  "Says *so* with b.\nTwice.\n\n→ bool\nParameters:\n• const char * path\n"
                                  "• size_t offset (aka unsigned long)");
    check_answer("### macro `A`\\n\\n---\\n```cpp\\n#define A 1\\n```", "macro A\n\n#define A 1");
    check_answer("### field `a`\\n\\n---\\nType: `int`  \\nSize: 4 bytes\\n\\nNote: this.\\n\\n---\\n```cpp\\nint a\\n```",
                 "field a\n\nint a\n\nType: int\nSize: 4 bytes\n\nNote: this.");

    // Without a heading everything keeps its place.
    check_answer("```c\\nint a\\n```\\n---\\nOne\\ntwo.\\n\\n```\\nlast\\n```", "int a\n\nOne two.\n\nlast");
    check_answer("1. a\\n2) b\\n   more\\n  * c\\n\\n# Big\\n**bold** 2 ** 3 __x__ a_b_c", "1. a\n2) b more\n  • c\n\nBig\nbold 2 ** 3 __x__ a_b_c");
    check_answer("a &lt;b&gt; &copy; [l](u) `` x ` `` `open", "a <b> &copy; [l](u) x ` `open");
    check_answer("|a|b|\\n|-|-|\\n|1|2|\\n\\n> said\\n> so", "|a|b|\n|-|-|\n|1|2|\n\n> said\n> so");
    check_answer("text\\n\\n    one\\n\\n      two\\n\\n~~~\\nnever closed", "text\n\none\n\n  two\n\nnever closed");
    check_answer("    code", "code");
    check_answer("```c\\n```\\na", "a");

    // Looks.
    const Theme *theme = theme_for(false);
    char result[2048];
    float left;
    float top;
    snprintf(result, sizeof result, "{\"contents\":{\"kind\":\"markdown\",\"value\":\"%s\"}}", function_answer);
    open_answer(result, &left, &top);
    CHECK(item_of("Z", 0)->color == theme->text && !item_of("Z", 0)->bold);
    CHECK(item_of("Z", 1)->color == theme->kinds[KIND_FUNCTION] && item_of("Z", 1)->y > item_of("Z", 0)->y);
    CHECK(item_of("P", 0)->color == theme->muted && item_of("S", 0)->color == theme->text);
    const DrawItem *first = item_of("f", 0);
    CHECK(first->bold && first->y == top && first->x == left);
    const Frame *frame = app_draw();
    size_t boxes = 0;

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];
        boxes += item->text_length == 0 && item->color == theme->background && item->y >= top;
    }

    // The name, the file, the code and what is in the sentence.
    CHECK(boxes == 4);

    // The same text as plain text stays as it is.
    open_answer("{\"contents\":{\"kind\":\"plaintext\",\"value\":\"# `a`\"}}", &left, &top);
    CHECK(shows("#`a`"));
    stop();
}

static void test_selecting_information(void) {
    fake_file("/a.c", "int a = one;\n");
    start("/a.c");
    begin_server(extras);
    float cell = 13 * 0.6f;
    float height = app_cursor_box().height;
    float left;
    float top;
    open_answer("{\"contents\":\"first word\\n\\nlast\"}", &left, &top);

    // Without a selection, copying is about the document.
    app_command(COMMAND_COPY);
    CHECK(fake.clipboard_length == 13 && !shows("last"));

    open_answer("{\"contents\":\"first word\\n\\nlast\"}", &left, &top);
    app_mouse_down(left + 7 * cell, top + 3, 2, false);
    app_mouse_up();
    CHECK(copies("word") && shows("last") && cursor_offset() == 0);
    app_mouse_down(left + 7 * cell, top + 3, 3, false);
    app_mouse_up();
    CHECK(copies("first word"));
    app_mouse_down(left + 2 * cell, top + 3, 1, false);
    app_mouse_drag(left + 3 * cell, top + 2.5f * height);
    app_mouse_up();
    CHECK(copies("rst word\n\nlas"));
    app_mouse_down(left + 1 * cell, top + 2.5f * height, 1, false);
    app_mouse_drag(left + 6 * cell, top + 3);
    app_mouse_up();
    CHECK(copies("word\n\nl"));
    app_mouse_down(left, top + 3, 1, true);
    app_mouse_up();
    CHECK(copies("first word\n\nl"));

    // It stays while something is selected, also when the mouse is elsewhere.
    app_mouse_move(20, 500);
    fake_wait(2);
    CHECK(shows("last") && copies("first word\n\nl"));
    app_follow(left + 7 * cell, top + 3);
    app_mouse_up();
    CHECK(shows("last") && cursor_offset() == 0);
    app_mouse_move(20, 500);
    fake_wait(2);
    CHECK(!shows("last"));

    // An answer that comes while the problem is selected leaves that selected.
    const SaidProblem problems[] = {{0, 8, 11, 1, "unknown"}, {0}};
    say_problems("file:///a.c", 1, problems);
    float x;
    float y;
    point_at(9, 0, &x, &y);
    app_mouse_move(x, y);
    fake_wait(0.5);
    app_mouse_down(left + 2 * cell, top + 3, 2, false);
    app_mouse_up();
    CHECK(copies("unknown") && say_result("textDocument/hover", "{\"contents\":\"more\"}") && shows("more"));
    CHECK(copies("unknown") && app_key(KEY_ESCAPE, 0) && !shows("more"));
    stop();
}

static void fuzz_markdown(uint64_t seed) {
    static const char *const parts[] = {"\\n", "\\n", "\\n\\n", " ", "    ", "\\t", "```", "```c", "~~~", "`", "``", "**", "*", "#", "### ",
                                        "- ", "1. ", "---", "\\\\", "&lt;", "&", "|", "> ", "→ ", "Type: ", "word", "int a", "(", "\\r\\n", "\xC3\xA6",
                                        " (aka ", "long_long_long_long_long_long_long_long_long_word"};
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 11;
    fake_file("/a.c", "int abc = one;\n");
    start("/a.c");
    app_resize(500, 300, 2);
    begin_server(extras);

    for (int round = 0; round < 15; round++) {
        char markdown[2048] = "";
        char result[2200];

        for (unsigned count = 1 + random_number(&random) % 40; count > 0; count--) {
            strcat(markdown, parts[random_number(&random) % (sizeof parts / sizeof *parts)]);
        }

        app_key(KEY_ESCAPE, 0);
        app_command(COMMAND_DOCUMENT_START);
        app_command(COMMAND_DESCRIBE);
        snprintf(result, sizeof result, "{\"contents\":{\"kind\":\"markdown\",\"value\":\"%s\"}}", markdown);
        CHECK(say_result("textDocument/hover", result));

        for (int step = 0; step < 6; step++) {
            float x = (float)(random_number(&random) % 500);
            float y = (float)(random_number(&random) % 300);
            app_mouse_move(x, y);
            app_scroll(0, y - 150);

            if (app_over_text(x, y) && y > 40) {
                app_mouse_down(x, y, 1 + (int)(random_number(&random) % 3), random_number(&random) % 4 == 0);
                app_mouse_drag(y, x);
                fake_wait(0.2);
                app_mouse_up();
            }

            app_command(COMMAND_COPY);
            CHECK(app_draw()->count > 0);
        }
    }

    stop();
}

static void random_place(uint64_t *random, char *text, size_t size) {
    unsigned line = random_number(random) % 6;
    unsigned character = random_number(random) % 12;
    snprintf(text, size, "\"range\":{\"start\":{\"line\":%u,\"character\":%u},\"end\":{\"line\":%u,\"character\":%u}}", line,
             character, line + random_number(random) % 2, character + random_number(random) % 3);
}

static const char everything[] =
    "{\"textDocumentSync\":2,\"hoverProvider\":true,\"definitionProvider\":true,"
    "\"completionProvider\":{\"triggerCharacters\":[\".\"]}}";

static void check_server_is_needed(void) {
    bool needed = app.right.path;

    for (size_t i = 0; i < tab_count(); i++) {
        const char *path = side_of(tab_at(i))->path;
        needed |= path && strcmp(path + strlen(path) - 2, ".c") == 0;
    }

    CHECK(server_runs() == needed);
}

// A server that answers at any time, also with nonsense.
static void fuzz_server(uint64_t seed) {
    static const char *const words[] = {"a", "ab", "b", ".", "\"", "\n", " ", "(", "\xC3\xA6", "x"};
    static const uint32_t keys[] = {KEY_UP, KEY_DOWN, KEY_ENTER, KEY_TAB, KEY_BACKSPACE, KEY_ESCAPE, KEY_LEFT, KEY_PAGE_DOWN,
                                    KEY_F8, KEY_DELETE, KEY_F12};
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 7;
    fake_file("/a.c", "int abc;\n\"ab\";\nab.a\n");
    start_somewhere(seed);
    fake_file("/b.c", "ab;\nabc");
    fake_file("/n.txt", "ab;\nabc");
    app_resize(400, 300, 2);
    begin_server(everything);
    int started = fake.programs_started;
    char answer[512];

    for (int step = 0; step < 150; step++) {
        const char *word = words[random_number(&random) % 10];
        float x = (float)(random_number(&random) % 400);
        float y = (float)(random_number(&random) % 300);
        char place[256];
        char message[2048];

        switch (random_number(&random) % 12) {
        case 0:
        case 1:
        case 2:
            type(word);
            break;
        case 3:
        case 4:
            app_key(keys[random_number(&random) % 11], 0);
            break;
        case 5:
            app_command(random_number(&random) % 2 ? COMMAND_SUGGEST : COMMAND_DESCRIBE);
            break;
        case 6:
            fake_answer(DONT_SAVE);
            app_command(random_number(&random) % 2 ? COMMAND_UNDO : COMMAND_GO_BACK);
            fake_forget_answers();
            break;
        case 7:
            app_mouse_move(x, y);
            app_scroll(0, y - 150);
            break;
        case 8:
            fake_answer(DONT_SAVE);

            if (random_number(&random) % 2) {
                app_follow(x, y);
            } else {
                app_mouse_down(x, y, 1, false);
            }

            app_mouse_up();
            fake_forget_answers();

            if (tab_count() == 0) {
                app_open("/a.c");
            }
            break;
        case 9:
            random_place(&random, place, sizeof place);
            snprintf(message, sizeof message,
                     "{\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":\"file:///a.c\","
                     "\"diagnostics\":[{%s,\"message\":\"a long message that needs more than one row of the popup\"}]}}",
                     place);
            if (server_runs()) {
                say(message);
            }
            break;
        case 10:
            random_place(&random, place, sizeof place);
            snprintf(message, sizeof message, "{\"uri\":\"file:///%s\",\"contents\":\"word\\n\\nword\",%s}",
                     random_number(&random) % 2 ? "a.c" : "b.c", place);
            switch (random_number(&random) % 8) {
            case 4:
                app_command(COMMAND_FIRST_TAB + random_number(&random) % 3);
                break;
            case 5:
                fake_answer(DONT_SAVE);
                app_close_tab();
                fake_forget_answers();
                app_open("/a.c");
                break;
            case 0:
                app_command(COMMAND_FOCUS_LEFT);
                break;
            case 1:
                app_command(COMMAND_FOCUS_RIGHT);
                break;
            case 2:
                app_close_source();
                break;
            case 3:
                fake_answer(DONT_SAVE);
                app_open((const char *[]){"/a.c", "/b.c", "/n.txt"}[random_number(&random) % 3]);
                fake_forget_answers();
                break;
            case 6:
                app_command(COMMAND_NEW);
                break;
            case 7:
                fake_answer(DONT_SAVE);
                if (tab_count() > 1) {
                    app_close_tab();
                }
                fake_forget_answers();
                break;
            }
            if (server_runs()) {
                say_result(random_number(&random) % 2 ? "textDocument/hover" : "textDocument/definition", message);
            }
            break;
        default: {
            char other[256];
            random_place(&random, place, sizeof place);
            random_place(&random, other, sizeof other);
            snprintf(message, sizeof message,
                     "{\"isIncomplete\":%s,\"items\":[{\"label\":\"abc\"},{\"label\":\"b\",\"textEdit\":{\"newText\":\"b\\\"\","
                     "%s}},{\"label\":\"ab\",\"additionalTextEdits\":[{\"newText\":\"\\n\",%s}]},{\"label\":\"\"}]}",
                     random_number(&random) % 2 ? "true" : "false", place, other);
            if (server_runs()) {
                say_suggestions(message);
            }
            break;
        }
        }

        if (random_number(&random) % 60 == 0 && server_runs()) {
            fake_program_end();

            if (!server_runs()) {
                break;
            }
        }

        check_server_is_needed();

        if (fake.programs_started != started) {
            started = fake.programs_started;
            snprintf(answer, sizeof answer, "{\"id\":1,\"result\":{\"capabilities\":%s}}", everything);
            say(answer);
        }

        // Opening another file asks about unsaved changes.
        fake_answer(random_number(&random) % 2 ? DONT_SAVE : CANCEL);
        fake_wait(random_number(&random) % 4 ? 0 : 0.6);
        fake_forget_answers();
        const Frame *frame = app_draw();
        CHECK(frame->count > 0 && frame->count < 200000);
        CHECK(cursor_offset() <= 100000);
    }

    stop();
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 20;
    test_missing_language();
    use_languages("build/home");
    test_open_edit_save();
    test_start_view();
    test_workspace();
    test_closing_workspace();
    test_tabs();
    test_tab_bar();
    test_file_icons();
    test_sidebar();
    test_sidebar_changes();
    test_sidebar_links();
    test_long_sidebar();
    test_sidebar_width();
    test_beside_sidebar();
    test_saving_all();
    test_panel();
    test_reload();
    test_typing_during_save();
    test_failed_save_keeps_work();
    test_closing();
    test_changed_on_disk();
    test_new_document();
    test_recovery();
    test_recovering_tabs();
    test_encodings();
    test_find();
    test_input_methods();
    test_pairs();
    test_pairs_in_code();
    test_mouse();
    test_colors();
    test_idle();
    test_problems();
    test_suggestions();
    test_information();
    test_information_nearby();
    test_markdown();
    test_selecting_information();
    test_definition();
    test_same_file();
    test_right_side();
    test_server_across_tabs();
    test_stopping_server();
    test_right_side_across_tabs();
    test_preview();
    test_nowhere_to_go();
    test_marks();

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        fuzz(seed);
        fuzz_sidebar(seed);
        fuzz_server(seed);
        fuzz_markdown(seed);
    }

    printf("app: passed, seeds %llu to %llu\n", (unsigned long long)first, (unsigned long long)(first + rounds - 1));
}
