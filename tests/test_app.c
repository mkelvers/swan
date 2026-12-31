#include "examples.h"

#include "actions/action.h"
#include "actions/commanding.h"
#include "app.h"
#include "documents/closing.h"
#include "documents/opening.h"
#include "documents/tabs.h"
#include "editor/text/allocate.h"
#include "editor/text/walk.h"
#include "fake_server.h"
#include "language/information.h"
#include "language/syntax/languages.h"
#include "settings/applying.h"
#include "sides.h"
#include "view/draw.h"
#include "view/file_icons.h"
#include "view/scroll.h"
#include "view/theme.h"
#include "workspace.h"

#include <math.h>
#include <sys/wait.h>


enum { SAVE = 0, DONT_SAVE = 1, CANCEL = 2 };

static void start(const char *path) {
    fake.may_quit = app_may_close;
    app_start(&path, path ? 1 : 0);
    app_resize(800, 600, 2);
}

static void stop(void) {
    fake_finish_work();
    app_stop();
    // The background can still be freeing a large list.
    fake_finish_begun();
    fake_reset();
}

static void type(const char *text) {
    app_text(text, strlen(text), NO_REPLACEMENT, NO_REPLACEMENT);
}

static bool shows(const char *wanted);
static LineState state_of(size_t line);
static bool server_runs(void);

// The title has the name of the workspace, so it doesn't say which file is current.
static const char *current_path(void) {
    return !current_tab() ? fake.title : app.left.path ? app.left.path : "";
}

static void test_languages_at_start(void) {
    char home[] = "build/start-home-XXXXXX";
    CHECK(mkdtemp(home));
    // Swan looks for languages once, so this needs a Swan of its own.
    pid_t child = fork();
    CHECK(child >= 0);

    if (child == 0) {
        use_c(home);
        char path[PATH_MAX];
        snprintf(path, sizeof path, "%s/.swan/languages.toml", home);
        FILE *file = fopen(path, "w");
        CHECK(file && fputs("languages = [\"c\", \"nosuch\"]\n", file) >= 0 && fclose(file) == 0);
        app_prepare();
        Language *c = language_called("c");
        fake_finish_work();
        CHECK(c->ahead && !c->rules);
        fake_file("/a.c", "int a;\n");
        start("/a.c");
        CHECK(!c->ahead && c->rules && shows("●"));
        stop();
        _exit(0);
    }

    int result;
    CHECK(waitpid(child, &result, 0) == child && result == 0);
    platform_delete_folder(home);
}

// Files are fake here, so an install would be missing some. Later runs would take it for a complete one.
static void test_missing_language(void) {
    char home[] = "build/empty-home-XXXXXX";
    CHECK(mkdtemp(home));
    link_folder("resources/languages", home, ".swan");
    // Swan looks for languages once, so this needs a process of its own.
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

static void test_leftovers(void) {
    char home[] = "build/leftovers-home-XXXXXX";
    CHECK(mkdtemp(home));
    link_folder("resources/languages", home, ".swan");
    // Swan looks for languages once, so this needs a Swan of its own.
    pid_t child = fork();
    CHECK(child >= 0);

    if (child == 0) {
        static const char *const places[] = {"temporary", "Library/Application Support/Swan/Servers",
                                             "Library/Application Support/Swan/Languages"};
        char paths[3][PATH_MAX];
        char temporary[PATH_MAX];
        CHECK(realpath(home, temporary) && strlcat(temporary, "/temporary", sizeof temporary) < sizeof temporary);

        for (int i = 0; i < 3; i++) {
            // No process has a number this high.
            snprintf(paths[i], sizeof paths[i], "%s/%s/swan-editor-999999-abcdef", home, places[i]);
            CHECK(platform_make_folder(paths[i]));
        }

        CHECK(setenv("HOME", home, 1) == 0 && setenv("TMPDIR", temporary, 1) == 0);
        start(NULL);
        stop();

        for (int i = 0; i < 3; i++) {
            CHECK(access(paths[i], F_OK) != 0);
        }

        _exit(0);
    }

    int result;
    CHECK(waitpid(child, &result, 0) == child && result == 0);
    platform_delete_folder(home);
}

static void install_servers(void) {
    app_command(COMMAND_PANEL);
    type("install servers");
    CHECK(shows("language: install servers") && app_key(KEY_ENTER, 0));
}

static float progress(void) {
    const Frame *frame = app_draw();
    uint32_t color = theme_for(false)->accent;

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];

        if (item->x == 0 && item->y == 0 && item->height == 2 && item->color == color) {
            return item->width / app.width;
        }
    }

    return 0;
}

// The programs that download are missing here too, so every download fails.
static void test_missing_server(void) {
    fake.programs_missing = true;
    fake_file("/a.c", "int a;");
    start("/a.c");
    CHECK(progress() > 0 && progress() < 1 && !shows("●"));
    install_servers();
    fake_finish_work();
    int runs = fake.runs;
    CHECK(runs > 0 && fake.programs_started == 0 && progress() == 0);

    float x = app.width - 25;
    float y = app.height - 18;
    CHECK(shows("●") && !shows("Couldn’t"));
    app_mouse_move(x, y);
    CHECK(shows("bash: Couldn’t install Node."));
    // Those that failed for the same reason share it.
    CHECK(shows("c, go, ") && shows("toml: Couldn’t install its language server."));
    // Without Node there is no point in trying the others that need it.
    CHECK(!shows("json") && !shows("svelte"));
    app_mouse_move(x - 200, y - 200);
    CHECK(shows("●") && !shows("Couldn’t"));
    app_mouse_move(x, y);
    app_mouse_leave();
    CHECK(shows("●") && !shows("Couldn’t"));

    fake_wait(60);
    type("x");
    CHECK(shows("●") && fake.runs == runs);
    CHECK(!app_over_text(x, y));
    app_mouse_down(x, y, 1, false);
    app_mouse_up();
    CHECK(!shows("●") && app_over_text(x, y));

    install_servers();
    fake_finish_work();
    CHECK(fake.runs == 2 * runs && shows("●"));
    app_command(COMMAND_UNDO);
    stop();
}

static void test_waits_for_programs(void) {
    fake.programs_unknown = true;
    fake_file("/a.c", "int a;");
    start("/a.c");
    fake_finish_work();
    type("x");
    CHECK(fake.programs_started == 0 && fake.runs == 0 && fake.found_programs);
    fake.found_programs();
    CHECK(fake.programs_started == 1);
    begin_server("{\"textDocumentSync\":2}");
    fake_finish_work();
    stop();
}

static void test_servers_there(void) {
    fake_file("/a.c", "int a;");
    start("/a.c");
    fake_finish_work();
    // The servers were checked less than a day ago.
    CHECK(fake.runs == 0 && progress() == 0 && !shows("●"));

    install_servers();
    CHECK(progress() > 0);
    fake_finish_work();
    CHECK(fake.runs > 0 && progress() == 0 && shows("●") && fake.questions == 0);
    app_mouse_move(app.width - 25, app.height - 18);
    CHECK(shows("svelte, ") && shows(": Couldn’t update its language server."));
    // The one for C comes with the developer tools.
    CHECK(!shows("c: Couldn’t") && !shows("c, go, ") && server_runs());
    stop();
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

static void test_schema(void) {
    char settings[PATH_MAX];
    char schema[PATH_MAX];
    snprintf(settings, sizeof settings, "%s/.swan/settings.toml", getenv("HOME"));
    snprintf(schema, sizeof schema, "%s/.swan/settings.schema.json", getenv("HOME"));
    fake_file("/swan/settings.schema.json", "new");
    start(NULL);
    CHECK(!fake_contents(schema));
    stop();

    fake_file("/swan/settings.schema.json", "new");
    fake_file(settings, "theme = \"dark\"\n");
    start(NULL);
    CHECK(strcmp(fake_contents(schema), "new") == 0 && strcmp(fake_contents(settings), "theme = \"dark\"\n") == 0);
    int64_t written = platform_stamp(schema).modified;
    app_stop();
    start(NULL);
    CHECK(platform_stamp(schema).modified == written);
    app_stop();
    fake_file(schema, "old");
    start(NULL);
    CHECK(strcmp(fake_contents(schema), "new") == 0);
    stop();
}

static void test_start_view(void) {
    start(NULL);
    CHECK(fake.start_shown && app_draw()->count == 0);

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

    app_command(COMMAND_NEW);
    type("new");
    fake_choose("/project/b.txt");
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake.chosen_in, "/project") == 0 && strcmp(fake_contents("/project/b.txt"), "new") == 0);

    fake_file("/downloads/c.txt", "other");
    app_open("/downloads/c.txt");
    CHECK(strcmp(current_path(), "/downloads/c.txt") == 0 && strcmp(workspace_folder(), "/project") == 0);
    app_command(COMMAND_SAVE_AS);
    CHECK(strcmp(fake.chosen_in, "") == 0);

    CHECK(app_close_tab() && app_close_tab() && app_close_tab() && !app_close_tab());
    CHECK(!fake.start_shown && strcmp(current_path(), "/project") == 0 && strcmp(workspace_folder(), "/project") == 0);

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

    start("/a.txt");
    app_command(COMMAND_OPEN);
    CHECK(!workspace_folder() && strcmp(fake.chosen_in, "") == 0);

    CHECK(!fake.start_shown && app_close_tab() && fake.start_shown && !app_close_tab());
    stop();
}

// People write both in the same list of keys, so an action can't have the name of a command.
static void test_action_names(void) {
    for (const Action *action = first_action(); action; action = action->next) {
        CHECK(command_named(action->name) == COMMAND_NONE);
    }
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

    app_open("/project/a.txt");
    run_action("workspace: close");
    CHECK(!fake.start_shown && strcmp(current_path(), "/project/a.txt") == 0);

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

    app_open("/c.txt");
    CHECK(app_key('3', MODIFIER_COMMAND) && strcmp(current_path(), "/b.txt") == 0 && holds("my bee"));
    CHECK(app_key('1', MODIFIER_COMMAND) && strcmp(current_path(), "/a.txt") == 0);
    CHECK(app_key('3', MODIFIER_COMMAND) && strcmp(current_path(), "/b.txt") == 0);

    CHECK(app_key('4', MODIFIER_COMMAND) && app_key('9', MODIFIER_COMMAND) && strcmp(current_path(), "/b.txt") == 0);

    app_command(COMMAND_FIND);
    CHECK(app_key('2', MODIFIER_COMMAND) && strcmp(current_path(), "/c.txt") == 0);
    app_command(COMMAND_CANCEL);

    app_compose("x", 1, 1);
    app_command(COMMAND_FIRST_TAB);
    CHECK(app_input_context().composition->length == 0);
    app_command(COMMAND_FIRST_TAB + 1);
    CHECK(app_input_context().composition->length == 0 && holds("sea"));

    app_resize(500, 400, 2);
    app_command(COMMAND_ZOOM_IN);
    app_open("/a.txt");
    CHECK(app.left.view.width == 500 && app.left.view.scroll_y > scrolled && app_draw()->count > 0);

    fake_file("/c.txt", "ocean");
    app_open("/c.txt");
    CHECK(holds("ocean"));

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

static bool has_tabs(const char *const *paths, size_t count) {
    bool same = tab_count() == count;

    for (size_t i = 0; same && i < count; i++) {
        same = strcmp(side_of(tab_at(i))->path, paths[i]) == 0;
    }

    return same;
}

static void test_opening_several(void) {
    fake_file("/one/", "");
    fake_file("/two/", "");
    fake_file("/a.txt", "a");
    fake_file("/b.txt", "b");
    fake_file("/c.txt", "c");
    fake_file("/d.txt", "d");
    fake_file("/e.txt", "e");
    fake_file_bytes("/bad.txt", "\xFF\xFE" "a", 3);

    start(NULL);
    app_open_all(NULL, 0);
    CHECK(tab_count() == 0 && fake.start_shown);
    app_open_all((const char *[]){"/a.txt", "/one", "/b.txt", "/b.txt", "/c.txt"}, 5);
    CHECK(has_tabs((const char *[]){"/a.txt", "/b.txt", "/c.txt"}, 3));
    CHECK(strcmp(current_path(), "/c.txt") == 0 && !workspace_folder() && fake.questions == 0);

    type("my ");
    app_command(COMMAND_FIRST_TAB);
    app_open_all((const char *[]){"/d.txt", "/c.txt", "/e.txt"}, 3);
    CHECK(has_tabs((const char *[]){"/a.txt", "/d.txt", "/e.txt", "/b.txt", "/c.txt"}, 5));
    CHECK(strcmp(current_path(), "/e.txt") == 0 && !fake.modified);
    app_open_all((const char *[]){"/a.txt", "/c.txt", "/two"}, 3);
    CHECK(strcmp(current_path(), "/c.txt") == 0 && fake.modified && holds("my c") && tab_count() == 5);

    app_command(COMMAND_FIRST_TAB);
    CHECK(app_close_tab() && tab_count() == 4 && fake.questions == 0);
    app_open_all((const char *[]){"/bad.txt", "/a.txt", "/bad.txt"}, 3);
    CHECK(fake.questions == 2 && strstr(fake.last_question, "Couldn’t open “bad.txt”"));
    CHECK(tab_count() == 5 && strcmp(current_path(), "/a.txt") == 0);

    fake_answer(CANCEL);
    app_open_all((const char *[]){"/one", "/two"}, 2);
    CHECK(tab_count() == 5 && !workspace_folder());
    fake_answer(DONT_SAVE);
    app_open_all((const char *[]){"/one", "/two"}, 2);
    CHECK(tab_count() == 0 && strcmp(workspace_folder(), "/one") == 0);
    app_open_all((const char *[]){"/two", "/a.txt"}, 2);
    CHECK(tab_count() == 1 && strcmp(workspace_folder(), "/one") == 0);
    stop();

    fake_file("/one/", "");
    fake_file("/two/", "");
    fake_file("/a.txt", "a");
    fake_file("/b.txt", "b");
    app_start((const char *[]){"/a.txt", "/one", "/b.txt"}, 3);
    CHECK(has_tabs((const char *[]){"/a.txt", "/b.txt"}, 2));
    CHECK(strcmp(current_path(), "/b.txt") == 0 && !workspace_folder());
    fake_finish_work();
    app_stop();
    app_start((const char *[]){"/two", "/one"}, 2);
    CHECK(tab_count() == 0 && strcmp(workspace_folder(), "/two") == 0);
    stop();
}

static int stamps_for_opening(size_t count, bool error) {
    enum { MOST = 200 };
    static char names[MOST][16];
    const char *paths[MOST];

    for (size_t i = 0; i < count; i++) {
        snprintf(names[i], sizeof names[i], "/%zu.txt", i);
        fake_file(names[i], "a");
        paths[i] = names[i];
    }

    if (error) {
        fake_file_bytes(paths[0], "\xFF\xFE" "a", 3);
    }

    start(NULL);
    int before = fake.stamps;
    app_open_all(paths, count);
    int stamps = fake.stamps - before;
    CHECK(tab_count() == count - error);
    stop();

    return stamps;
}

static void replace_a(void) {
    fake_file("/a.txt", "newer");
    fake_link("/link.txt", "/a.txt");
}

static void write_into_a(void) {
    fake_rewrite("/a.txt", "newest");
    fake_link("/link.txt", "/a.txt");
}

static void write_save_of_a(void) {
    save_job_run(tab_of("/a.txt")->save);
    fake_link("/link.txt", "/a.txt");
}

static void open_while_asking(void) {
    app_open("/c.txt");
    replace_a();
    app_open("/link.txt");
    CHECK(strcmp(current_path(), "/a.txt") == 0);
}

static void test_opening_many(void) {
    CHECK(stamps_for_opening(200, false) <= 2 * stamps_for_opening(100, false) + 10);
    CHECK(stamps_for_opening(200, true) <= 2 * stamps_for_opening(100, true) + 10);

    fake_file("/a.txt", "a");
    fake_file("/b.txt", "b");
    fake_file("/c.txt", "c");
    fake_file_bytes("/bad.txt", "\xFF\xFE" "a", 3);
    start("/a.txt");
    app_open("/b.txt");

    replace_a();
    app_open_all((const char *[]){"/link.txt", "/c.txt"}, 2);
    CHECK(tab_count() == 3);
    fake.while_asking = replace_a;
    app_open_all((const char *[]){"/bad.txt", "/link.txt", "/c.txt"}, 3);
    CHECK(tab_count() == 3 && fake.questions == 1);

    fake_file("/new.txt", "new");
    fake.while_reading = write_into_a;
    app_open_all((const char *[]){"/a.txt", "/new.txt", "/link.txt"}, 3);
    CHECK(tab_count() == 4);
    replace_a();
    app_open("/link.txt");
    CHECK(tab_count() == 4 && strcmp(current_path(), "/a.txt") == 0);

    // Files are opened from outside while an error is shown.
    fake.while_asking = open_while_asking;
    app_open_all((const char *[]){"/c.txt", "/bad.txt", "/b.txt"}, 3);
    CHECK(tab_count() == 4 && fake.questions == 2);

    // Two disks can use the same number for different files.
    fake_link("/disk/a.txt", "/a.txt");
    fake_rewrite("/disk/a.txt", "of another disk");
    app_open("/disk/a.txt");
    CHECK(tab_count() == 5 && strcmp(current_path(), "/disk/a.txt") == 0);

    fake_file("/d.txt", "d");
    fake_link("/also-d.txt", "/d.txt");
    app_open_all((const char *[]){"/d.txt", "/also-d.txt"}, 2);
    CHECK(tab_count() == 6);
    stop();
}

static void test_saving_while_opening(void) {
    fake_file("/a.txt", "a");
    fake_file("/b.txt", "b");
    start("/a.txt");
    type("my ");
    app_command(COMMAND_SAVE);
    fake.while_reading = write_save_of_a;
    app_open_all((const char *[]){"/a.txt", "/b.txt", "/link.txt"}, 3);
    CHECK(tab_count() == 2 && !fake.while_reading && strcmp(current_path(), "/a.txt") == 0);
    fake_finish_work();
    CHECK(!fake.modified);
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

    fake_answer(CANCEL);
    app_open("/project");
    CHECK(fake.questions == 1 && tab_count() == 4 && !workspace_folder());
    CHECK(strcmp(fake.last_question, "Save changes to 3 files?") == 0);
    CHECK(strstr(fake.last_detail, "a.txt\nb.txt\nUntitled\n"));

    fake_answer(SAVE);
    app_open("/project");
    CHECK(strcmp(current_path(), "") == 0);
    fake_finish_work();
    CHECK(tab_count() == 4 && fake.modified && !workspace_folder());
    CHECK(strcmp(fake_contents("/a.txt"), "my a") == 0 && strcmp(fake_contents("/b.txt"), "my b") == 0);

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

    click(second, y);
    type("my ");
    click(first, y);
    fake_answer(CANCEL);
    click(close, y);
    CHECK(tab_count() == 2 && strstr(fake.last_question, "second.c") && strcmp(current_path(), "/first.c") == 0);
    fake_answer(DONT_SAVE);
    click(close, y);
    CHECK(tab_count() == 1 && strcmp(current_path(), "/first.c") == 0 && !is_drawn("×"));

    click(700, y);
    CHECK(tab_count() == 1 && cursor_offset() == 0);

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

    app_open("/a-very-long-name-that-goes-on-and-on-until-nobody-wants-to-read-it.txt");
    CHECK(is_drawn("…") && !shows("wants"));
    stop();
}

static bool in_order(const char *names) {
    char all[256] = "";

    for (size_t i = 0; i < tab_count(); i++) {
        strcat(all, display_name(tab_at(i)));
        strcat(all, " ");
    }

    return strcmp(all, names) == 0;
}

static void test_dragging_tabs(void) {
    fake_file("/a", "1");
    fake_file("/bbbbbbbbbb", "2");
    fake_file("/c", "3");
    start("/a");
    app_open("/bbbbbbbbbb");
    app_open("/c");
    float y = app.left.y / 2;
    float a = item_of("a", 0)->x;
    float b = item_of("b", 0)->x;
    float c = item_of("c", 0)->x;

    app_mouse_move(a, y);
    app_mouse_down(a, y, 1, false);
    app_mouse_drag(a + 3, y);
    CHECK(item_of("a", 0)->x == a);
    app_mouse_up();
    CHECK(in_order("a bbbbbbbbbb c ") && strcmp(current_path(), "/a") == 0);
    type("my ");

    app_mouse_down(a, y, 1, false);
    app_mouse_drag(a + 20, y);
    CHECK(item_of("a", 0)->x == a + 20 && item_of("b", 0)->x == b && !is_drawn("×"));
    app_mouse_drag(b + 20, y + 200);
    CHECK(item_of("a", 0)->x == b + 20 && item_of("b", 0)->x == a && item_of("c", 0)->x == c);
    CHECK(in_order("a bbbbbbbbbb c "));

    app_command(COMMAND_FIND);
    CHECK(app_key(KEY_ESCAPE, 0) && item_of("a", 0)->x == a && item_of("b", 0)->x == b && shows("Find"));
    app_mouse_drag(c, y);
    app_mouse_up();
    CHECK(in_order("a bbbbbbbbbb c "));
    app_key(KEY_ESCAPE, 0);

    app_mouse_down(a, y, 1, false);
    app_mouse_drag(700, y);
    app_mouse_up();
    CHECK(in_order("bbbbbbbbbb c a ") && cursor_offset() == 3 && fake.modified);
    app_key('1', MODIFIER_COMMAND);
    CHECK(strcmp(current_path(), "/bbbbbbbbbb") == 0 && holds("2") && !fake.modified);
    app_key('3', MODIFIER_COMMAND);
    CHECK(strcmp(current_path(), "/a") == 0 && cursor_offset() == 3 && fake.modified && holds("my 1"));
    app_command(COMMAND_UNDO);
    CHECK(holds("1") && !fake.modified);

    float last = item_of("a", 0)->x;
    app_mouse_down(last, y, 1, false);
    app_mouse_drag(item_of("c", 0)->x, y);
    app_mouse_up();
    CHECK(in_order("bbbbbbbbbb a c "));

    for (int i = 0; i < 4; i++) {
        app_mouse_down(a, y, 1, false);
        app_mouse_drag(700, y);

        if (i == 0) {
            app_key('2', MODIFIER_COMMAND);
        } else if (i == 1) {
            app_set_active(false);
            app_set_active(true);
        } else if (i == 2) {
            app_mouse_move(700, y);
        } else {
            app_command(COMMAND_PANEL);
            app_command(COMMAND_PANEL);
        }

        app_mouse_up();
        CHECK(in_order("bbbbbbbbbb a c "));
    }

    app_mouse_down(a, y, 1, false);
    app_mouse_drag(700, y);
    CHECK(app_close_tab());
    app_mouse_up();
    CHECK(in_order("a c "));

    app_key('2', MODIFIER_COMMAND);

    for (int i = 0; i < 20; i++) {
        app_command(COMMAND_NEW);
    }

    app_key('1', MODIFIER_COMMAND);
    app_mouse_down(a, y, 1, false);
    app_mouse_drag(799, y);
    CHECK(is_drawn("c"));

    for (int i = 0; i < 400; i++) {
        fake_wait(1.0 / 60);
    }

    CHECK(!is_drawn("c") && is_drawn("a"));
    app_mouse_up();
    CHECK(current_tab() == tab_at(tab_count() - 1) && strcmp(current_path(), "/a") == 0 && is_drawn("a"));

    float end = item_of("a", 0)->x;
    app_mouse_down(end, y, 1, false);
    app_mouse_drag(-100, y);

    for (int i = 0; i < 400; i++) {
        fake_wait(1.0 / 60);
    }

    CHECK(is_drawn("c") && app_key(KEY_ESCAPE, 0) && !is_drawn("c") && item_of("a", 0)->x == end);
    app_mouse_up();

    fake_file("/wwwwwwwwwwwwwwwwwwwwwwwwwwwwww", "4");
    app_key('1', MODIFIER_COMMAND);
    app_open("/wwwwwwwwwwwwwwwwwwwwwwwwwwwwww");
    app_resize(200, 300, 2);
    float wide = item_of("w", 0)->x;
    CHECK(tab_at(1) == current_tab());
    app_mouse_down(80, y, 1, false);
    app_mouse_drag(110, y);

    for (int i = 0; i < 30; i++) {
        fake_wait(1.0 / 60);
    }

    CHECK(item_of("w", 0)->x == wide + 30);
    app_mouse_up();
    CHECK(tab_at(1) == current_tab());
    app_mouse_down(80, y, 1, false);
    app_mouse_drag(199, y);

    for (int i = 0; i < 400; i++) {
        fake_wait(1.0 / 60);
    }

    app_mouse_up();
    CHECK(tab_at(tab_count() - 1) == current_tab());
    app_mouse_down(80, y, 1, false);
    app_mouse_drag(0, y);

    for (int i = 0; i < 400; i++) {
        fake_wait(1.0 / 60);
    }

    app_mouse_up();
    CHECK(tab_at(0) == current_tab());
    stop();
}

typedef struct {
    float x;
    float y;
    uint32_t color;
} Word;

// `x` is less than 0 if the sidebar doesn't have the name.
static Word listed(const char *name) {
    const Frame *frame = app_draw();
    size_t length = strlen(name);

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *first = &frame->items[i];
        size_t matched = 0;

        // The sidebar draws one character at a time, and each row on a line of its own.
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

static bool is_icon(const char *file, size_t length, const char *icon) {
    size_t name = strlen(icon);

    return length == name + 4 && memcmp(file, icon, name) == 0 && memcmp(file + name, ".svg", 4) == 0;
}

static bool has_icon(const char *name, const char *icon) {
    const Frame *frame = app_draw();
    Word word = listed(name);

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];

        if (item->icon && item->y == word.y) {
            bool arrow = strncmp(icon, "arrow_", 6) == 0;
            bool fainter = (item->color & 0xFF) < (word.color & 0xFF);
            return item->x + item->width <= word.x && item->color >> 8 == word.color >> 8 && fainter != arrow &&
                   is_icon(frame->text + item->text, item->text_length, icon);
        }
    }

    return false;
}

static bool icon_is(const char *name, const char *icon) {
    const char *file = file_icon(name);

    return is_icon(file, strlen(file), icon);
}

static void fake_icons(const char *name) {
    char path[64];
    size_t length;
    snprintf(path, sizeof path, "build/icons/%s", name);
    char *bytes = read_file(path, &length);
    snprintf(path, sizeof path, "/swan/icons/%s", name);
    fake_file(path, bytes);
    free(bytes);
}

static void test_file_icons(void) {
    CHECK(icon_is("main.c", "file"));
    stop_file_icons();
    fake_icons("material-icons.json");
    fake_icons("more.json");
    CHECK(icon_is("", "file") && icon_is("what", "file") && icon_is("a.unheard-of", "file") && icon_is(".", "file"));
    CHECK(icon_is("...", "file") && icon_is("rs", "file") && icon_is("java.unheard-of", "file"));
    CHECK(icon_is("main.c", "c") && icon_is("MAIN.C", "c") && icon_is("a.b.c", "c") && icon_is("main.h", "h"));
    CHECK(icon_is("Main.hs", "haskell") && icon_is(".gitignore", "git") && icon_is("a.zip", "zip"));
    CHECK(icon_is("a.erl", "erlang") && icon_is("a.hrl", "erlang") && icon_is("a.el", "lisp"));
    CHECK(icon_is("a.service", "systemd") && icon_is("devcontainer.json", "container.clone"));

    CHECK(icon_is("a.txt", "document") && icon_is("CMakeLists.txt", "cmake"));
    CHECK(icon_is("a.ts", "typescript") && icon_is("a.d.ts", "typescript-def") && icon_is("tsconfig.json", "tsconfig"));

    CHECK(icon_is("Dockerfile.unheard-of", "docker") && icon_is("LICENSE-MIT", "license"));
    CHECK(icon_is("main.c.unheard-of", "c") && icon_is("license.c", "c"));

    fake_file("/project/zoo/cat.hs", "");
    fake_file("/project/odd.thing", "");
    start("/project");
    CHECK(has_icon("zoo", "arrow_right") && has_icon("odd.thing", "file"));
    CHECK(listed("zoo").color == listed("odd.thing").color);
    float name = listed("zoo").x;
    click_name("zoo");
    CHECK(has_icon("zoo", "arrow_down") && has_icon("cat.hs", "haskell") && listed("zoo").x == name);
    click(name - 10, listed("zoo").y + 1);
    CHECK(has_icon("zoo", "arrow_right") && !is_listed("cat.hs"));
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

    start("/other/a.txt");
    CHECK(app.left.x == 0);
    app_open("/project");
    CHECK(app.left.x > 0 && !fake.start_shown && tab_count() == 0 && fake.lists == 1);

    CHECK(!is_listed("project") && strcmp(fake.title, "/project") == 0 && is_above("Bar", "empty") && is_above("empty", "zoo") && is_above("zoo", ".env"));
    CHECK(is_above(".env", ".gitignore") && is_above(".gitignore", "A.txt") && is_above("A.txt", "b.txt"));
    CHECK(!is_listed("cat.txt") && !is_listed("HEAD"));

    for (size_t i = 0; i < sizeof hidden / sizeof *hidden; i++) {
        char name[64];
        snprintf(name, sizeof name, "%.*s", (int)strcspn(hidden[i], "/"), hidden[i]);
        CHECK(!is_listed(name));
    }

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

    CHECK(!is_highlighted("A.txt"));
    click_name("A.txt");
    CHECK(strcmp(current_path(), "/project/A.txt") == 0 && is_highlighted("A.txt") && !is_highlighted("b.txt"));
    click_name("b.txt");
    CHECK(tab_count() == 2 && is_highlighted("b.txt") && !is_highlighted("A.txt"));
    type("my ");
    click_name("A.txt");
    click_name("b.txt");
    CHECK(tab_count() == 2 && strcmp(fake.title, "/project") == 0 && fake.modified && holds("my bee") && fake.questions == 0);

    app_open("/other/a.txt");
    CHECK(!is_highlighted("A.txt") && !is_highlighted("b.txt"));
    app_open("/project/zoo/cat.txt");
    CHECK(!is_highlighted("zoo") && !is_listed("cat.txt"));
    click_name("zoo");
    CHECK(is_highlighted("cat.txt"));

    click(30, 590);
    CHECK(tab_count() == 4 && strcmp(current_path(), "/project/zoo/cat.txt") == 0);
    CHECK(!app_over_text(30, 100) && app_over_text(app.left.x + 50, 100));
    app_command(COMMAND_PANEL);
    click(listed("A.txt").x, listed("A.txt").y + 1);
    CHECK(strcmp(current_path(), "/project/zoo/cat.txt") == 0);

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

    app_command(COMMAND_NEW);
    type("new");
    fake_choose("/project/a/new.txt");
    app_command(COMMAND_SAVE);
    CHECK(!is_listed("new.txt"));
    fake_finish_work();
    CHECK(is_above("two.txt", "new.txt") && is_above("new.txt", "one.txt") && is_highlighted("new.txt"));
    CHECK(is_listed("three.txt"));

    app_set_active(false);
    platform_delete("/project/a/one.txt");
    platform_delete("/project/c/three.txt");
    fake_file("/project/c", "now a file");
    fake_file("/project/d/four.txt", "4");
    CHECK(is_listed("one.txt") && !is_listed("d"));
    app_set_active(true);
    fake_finish_work();
    CHECK(!is_listed("one.txt") && !is_listed("three.txt") && is_listed("two.txt") && is_listed("new.txt"));
    CHECK(is_above("d", "c") && !is_listed("four.txt") && is_highlighted("new.txt"));

    size_t open = tab_count();
    platform_delete("/project/z.txt");
    click_name("z.txt");
    fake_finish_work();
    CHECK(tab_count() == open && !is_listed("z.txt") && strstr(fake.last_question, "Couldn’t open “z.txt”"));

    platform_delete("/project/c");
    fake_file("/project/c/three.txt", "3");
    click_name("c");
    fake_finish_work();
    CHECK(tab_count() == open && strcmp(workspace_folder(), "/project") == 0 && is_above("c", "d"));
    click_name("c");
    CHECK(is_listed("three.txt"));

    platform_delete("/project/a/new.txt");
    app_open("/project/c/three.txt");
    click_name("new.txt");
    CHECK(strcmp(current_path(), "/project/a/new.txt") == 0 && holds("new"));

    int questions = fake.questions;
    fake.unreadable = "/project/d";
    click_name("d");
    CHECK(fake.questions == questions + 1 && strstr(fake.last_question, "“d”") && !is_listed("four.txt"));
    fake.unreadable = NULL;
    click_name("d");
    CHECK(is_listed("four.txt"));
    fake.unreadable = "/project/d";
    app_set_active(true);
    fake_finish_work();
    CHECK(!is_listed("four.txt") && is_listed("d") && fake.questions == questions + 1);
    platform_delete("/project/d/four.txt");
    click_name("d");
    fake_finish_work();
    CHECK(fake.questions == questions + 2 && !is_listed("d"));

    fake.unreadable = "/project";
    app_open("/project");
    CHECK(fake.questions == questions + 3 && !is_listed("a"));
    fake.unreadable = NULL;
    app_set_active(true);
    fake_finish_work();
    CHECK(is_listed("a"));
    stop();
}

static void test_sidebar_links(void) {
    fake_file("/project/a.txt", "a");
    fake_link("/project/also.txt", "/project/a.txt");
    fake_folder_link("/project/loop", "/project");
    start("/project");

    click_name("loop");
    app_set_active(true);
    CHECK(shows("looploopa.txtalso.txta.txtalso.txt"));
    click(listed("a.txt").x + 1, listed("a.txt").y + 1);
    CHECK(strcmp(current_path(), "/project/loop/a.txt") == 0 && is_highlighted("a.txt"));

    click_name("also.txt");
    CHECK(tab_count() == 1);
    stop();
}

static bool is_selected(const char *name) {
    const Frame *frame = app_draw();
    Word word = listed(name);

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];

        if (item->x == 0 && item->width == app.left.x - 1 && item->color == theme_for(false)->selection &&
            item->y <= word.y && item->y + item->height > word.y) {
            return true;
        }
    }

    return false;
}

static void command_click(const char *name) {
    Word word = listed(name);
    CHECK(word.x >= 0);
    app_follow(word.x + 1, word.y + 1);
    app_mouse_up();
}

static void shift_click(const char *name) {
    Word word = listed(name);
    CHECK(word.x >= 0);
    app_mouse_down(word.x + 1, word.y + 1, 1, true);
    app_mouse_up();
}

// Unlike holds, this leaves the selection and the clipboard alone.
static bool text_is(const char *text) {
    size_t length = buffer_length(app.left.editor.buffer);
    char *own = malloc(length + 1);
    buffer_read(app.left.editor.buffer, 0, length, own);
    bool same = length == strlen(text) && memcmp(own, text, length) == 0;
    free(own);

    return same;
}

static void test_selecting_files(void) {
    fake_file("/project/a/one.txt", "1");
    fake_file("/project/a/two.txt", "2");
    fake_file("/project/b/", "");
    fake_file("/project/x.txt", "x");
    fake_file("/project/y.txt", "y");
    start("/project");

    click_name("a");
    CHECK(is_selected("a") && is_listed("one.txt"));
    click_name("x.txt");
    CHECK(!is_selected("a") && !is_selected("x.txt"));
    type("my ");
    CHECK(text_is("my x"));

    command_click("one.txt");
    command_click("y.txt");
    CHECK(is_selected("one.txt") && is_selected("y.txt") && !is_selected("b") && strcmp(current_path(), "/project/x.txt") == 0);
    command_click("one.txt");
    CHECK(!is_selected("one.txt") && is_selected("y.txt"));
    command_click("one.txt");
    shift_click("b");
    CHECK(is_selected("one.txt") && is_selected("two.txt") && is_selected("b") && !is_selected("a") && !is_selected("y.txt"));

    app_set_active(true);
    CHECK(is_selected("two.txt") && !is_selected("x.txt"));
    type("own ");
    CHECK(text_is("my own x") && !is_selected("two.txt"));

    click_name("a");
    CHECK(!is_listed("one.txt") && app_key(KEY_RIGHT, 0) && is_listed("one.txt") && is_selected("a"));
    CHECK(app_key(KEY_RIGHT, 0) && is_selected("one.txt") && app_key(KEY_DOWN, MODIFIER_SHIFT));
    CHECK(is_selected("one.txt") && is_selected("two.txt") && app_key(KEY_LEFT, 0) && is_selected("a"));
    CHECK(app_key(KEY_LEFT, 0) && !is_listed("one.txt") && app_key(KEY_UP, 0) && is_selected("a"));
    CHECK(app_key(KEY_END, 0) && is_selected("y.txt") && app_key(KEY_DOWN, MODIFIER_COMMAND));
    CHECK(strcmp(current_path(), "/project/y.txt") == 0 && !is_selected("y.txt"));
    command_click("b");
    CHECK(app_key('a', MODIFIER_COMMAND) && is_selected("a") && is_selected("y.txt") && text_is("y"));
    CHECK(app_key(KEY_BACKSPACE, 0) && text_is("y") && app_key(KEY_ESCAPE, 0) && !is_selected("a"));
    app_command(COMMAND_SELECT_ALL);
    type("z");
    CHECK(text_is("z"));
    stop();
}

static void copy_and_paste(const char *name, const char *folder, bool cut) {
    command_click(name);
    app_command(cut ? COMMAND_CUT : COMMAND_COPY);
    app_key(KEY_ESCAPE, 0);
    command_click(folder);
    app_command(COMMAND_PASTE);
    fake_finish_work();
}

static bool is_there(const char *path) {
    return exists(platform_stamp(path)) || platform_is_folder(path);
}

static void test_moving_files(void) {
    fake_file("/project/a/one.c", "int one;\n");
    fake_file("/project/a/deep/two.txt", "2");
    fake_file("/project/b/one.c", "other");
    fake_file("/project/c.txt", "c");
    start("/project");
    click_name("a");
    click_name("deep");
    click_name("two.txt");
    type("my ");
    app_open("/project/a/one.c");

    copy_and_paste("a", "b", true);
    CHECK(is_there("/project/b/a/one.c") && !is_there("/project/a") && fake.questions == 0);
    CHECK(strcmp(current_path(), "/project/b/a/one.c") == 0 && is_selected("a"));
    app_command(COMMAND_FIRST_TAB);
    CHECK(strcmp(current_path(), "/project/b/a/deep/two.txt") == 0 && text_is("my 2") && fake.modified);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake_contents("/project/b/a/deep/two.txt"), "my 2") == 0 && !is_there("/project/a/deep/two.txt"));

    CHECK(!platform_has_files());
    command_click("c.txt");
    app_key('z', MODIFIER_COMMAND);
    CHECK(is_there("/project/a/one.c") && !is_there("/project/b/a") && is_there("/project/b/one.c"));
    CHECK(strcmp(current_path(), "/project/a/deep/two.txt") == 0 && text_is("my 2"));
    app_key('z', MODIFIER_COMMAND | MODIFIER_SHIFT);
    CHECK(is_there("/project/b/a/one.c") && !is_there("/project/a"));
    app_key('z', MODIFIER_COMMAND);

    app_key(KEY_ESCAPE, 0);
    click_name("a");
    app_key(KEY_ESCAPE, 0);
    copy_and_paste("one.c", "b", true);
    CHECK(strcmp(fake_contents("/project/b/one copy.c"), "int one;\n") == 0 && !is_there("/project/a/one.c"));
    CHECK(strcmp(fake_contents("/project/b/one.c"), "other") == 0);
    app_key(KEY_ESCAPE, 0);
    int questions = fake.questions;
    copy_and_paste("a", "deep", true);
    CHECK(fake.questions == questions + 1 && strstr(fake.last_detail, "into itself") && is_there("/project/a/deep"));

    fake.changes_fail = true;
    app_key(KEY_ESCAPE, 0);
    copy_and_paste("c.txt", "b", true);
    CHECK(fake.questions == questions + 2 && strstr(fake.last_question, "Couldn’t move “c.txt”"));
    CHECK(is_there("/project/c.txt") && platform_has_files());
    fake.changes_fail = false;
    stop();
}

static void test_moving_saved_file(void) {
    fake_file("/project/a.txt", "a");
    fake_file("/project/b/", "");
    start("/project");
    click_name("a.txt");
    type("my ");
    fake.busy = true;
    app_command(COMMAND_SAVE);
    copy_and_paste("a.txt", "b", true);
    CHECK(is_there("/project/a.txt") && !is_there("/project/b/a.txt"));
    fake.busy = false;
    fake_wait(0.2);
    CHECK(!is_there("/project/a.txt") && strcmp(fake_contents("/project/b/a.txt"), "my a") == 0);
    CHECK(strcmp(current_path(), "/project/b/a.txt") == 0 && !fake.modified);
    stop();
}

static void test_copying_files(void) {
    fake_file("/project/a/one.txt", "1");
    fake_file("/project/b/", "");
    fake_file("/project/.env", "e");
    fake_file("/far/file.txt", "far");
    start("/project");
    click_name("a");
    app_key(KEY_ESCAPE, 0);
    copy_and_paste("one.txt", "b", false);
    CHECK(is_there("/project/a/one.txt") && is_there("/project/b/one.txt"));
    app_command(COMMAND_PASTE);
    fake_finish_work();
    app_command(COMMAND_PASTE);
    fake_finish_work();
    CHECK(is_there("/project/b/one copy.txt") && is_there("/project/b/one copy 2.txt"));

    app_command(COMMAND_COPY);
    app_command(COMMAND_PASTE);
    fake_finish_work();
    CHECK(is_there("/project/b/one copy 3.txt"));
    app_key(KEY_ESCAPE, 0);
    copy_and_paste(".env", ".env", false);
    CHECK(is_there("/project/.env copy"));

    app_key(KEY_ESCAPE, 0);
    copy_and_paste("a", "a", false);
    CHECK(is_there("/project/a copy/one.txt") && !is_there("/project/a/a"));

    app_key('z', MODIFIER_COMMAND);
    CHECK(!is_there("/project/a copy") && fake.questions == 0);
    app_key('z', MODIFIER_COMMAND | MODIFIER_SHIFT);
    CHECK(is_there("/project/a copy/one.txt"));

    const char *const far[] = {"/far/file.txt", "/far/gone.txt"};
    platform_copy_files(far, 2, false);
    app_command(COMMAND_PASTE);
    fake_finish_work();
    CHECK(is_there("/project/a copy/file.txt") && strstr(fake.last_question, "Couldn’t copy “gone.txt”"));

    app_open("/project/.env");
    command_click("b");
    app_command(COMMAND_PASTE);
    type("my ");
    fake_finish_work();
    CHECK(is_there("/project/b/file.txt") && !is_selected("file.txt"));
    type("own ");
    CHECK(text_is("my own e"));
    command_click("b");

    // A copy can finish after its workspace has closed.
    app_command(COMMAND_PASTE);
    fake_answer(DONT_SAVE);
    run_action("workspace: close");
    fake_finish_work();
    stop();
}

static void test_deleting_files(void) {
    fake_file("/project/a/one.txt", "1");
    fake_file("/project/a/two.txt", "2");
    fake_file("/project/b.txt", "b");
    fake_file("/project/c.txt", "c");
    start("/project");
    app_open("/project/a/one.txt");
    app_open("/project/c.txt");
    click_name("b.txt");
    command_click("a");
    command_click("b.txt");
    fake_answer(1);
    app_key(KEY_BACKSPACE, MODIFIER_COMMAND);
    fake_finish_work();
    CHECK(is_there("/project/a") && is_there("/project/b.txt") && tab_count() == 3);
    CHECK(strcmp(fake.last_question, "Are you sure you want to permanently delete 2 items?") == 0);
    CHECK(strstr(fake.last_detail, "b.txt") && strstr(fake.last_detail, "This cannot be undone."));

    fake_answer(0);
    fake.changes_fail = true;
    app_key(KEY_BACKSPACE, MODIFIER_COMMAND);
    fake_finish_work();
    CHECK(is_there("/project/a") && tab_count() == 3 && strstr(fake.last_question, "Couldn’t delete"));
    fake.changes_fail = false;

    fake_answer(0);
    app_key(KEY_BACKSPACE, MODIFIER_COMMAND);
    fake_finish_work();
    CHECK(!is_there("/project/a") && !is_there("/project/b.txt") && tab_count() == 1 && is_selected("c.txt"));
    CHECK(strcmp(current_path(), "/project/c.txt") == 0);

    app_key('z', MODIFIER_COMMAND);
    CHECK(!is_there("/project/a") && !is_there("/project/b.txt"));

    fake_file("/project/d.txt", "d");
    app_set_active(true);
    fake_finish_work();
    click_name("c.txt");
    type("my ");
    command_click("d.txt");
    fake_answer(0);
    app_key(KEY_BACKSPACE, MODIFIER_COMMAND);
    CHECK(strcmp(fake.last_question, "Are you sure you want to permanently delete “d.txt”?") == 0);
    CHECK(strcmp(fake.last_detail, "This cannot be undone.") == 0);
    app_key(KEY_ESCAPE, 0);
    fake_finish_work();
    CHECK(!is_there("/project/d.txt"));
    type("own ");
    CHECK(text_is("my own c"));

    command_click("c.txt");
    fake_answer(0);
    app_key(KEY_BACKSPACE, MODIFIER_COMMAND);
    CHECK(strcmp(fake.last_detail, "Unsaved changes will be lost. This cannot be undone.") == 0);
    fake_finish_work();
    CHECK(!is_there("/project/c.txt") && tab_count() == 0);
    stop();
}

static void test_undoing_copies(void) {
    fake_file("/project/a.txt", "1");
    start("/project");
    copy_and_paste("a.txt", "a.txt", false);
    CHECK(is_there("/project/a copy.txt"));
    app_open("/project/a copy.txt");
    type("my ");

    command_click("a.txt");
    fake_answer(1);
    app_key('z', MODIFIER_COMMAND);
    CHECK(is_there("/project/a copy.txt") && text_is("my 1"));
    CHECK(strcmp(fake.last_question, "Are you sure you want to delete “a copy.txt”?") == 0);
    CHECK(strcmp(fake.last_detail, "Unsaved changes will be lost.") == 0);
    fake_answer(0);
    app_key('z', MODIFIER_COMMAND);
    CHECK(!is_there("/project/a copy.txt") && tab_count() == 0);

    fake.changes_fail = true;
    app_key('z', MODIFIER_COMMAND | MODIFIER_SHIFT);
    CHECK(strstr(fake.last_question, "Couldn’t bring back") && !is_there("/project/a copy.txt"));
    stop();
}

static void right_click(const char *name) {
    Word word = listed(name);
    CHECK(word.x >= 0);
    app_mouse_move(word.x + 1, word.y + 1);
    app_right_click(word.x + 1, word.y + 1);
}

// The menu is on top, so the last one that is drawn counts.
static Word drawn_word(const char *name) {
    const Frame *frame = app_draw();
    size_t length = strlen(name);
    Word word = {-1, -1, 0};

    for (size_t i = 0; i < frame->count; i++) {
        size_t matched = 0;

        for (size_t j = i; j < frame->count && matched < length; j++) {
            const DrawItem *item = &frame->items[j];

            while (name[matched] == ' ') {
                matched++;
            }

            if (item->text_length != 1 || item->icon || item->y != frame->items[i].y ||
                frame->text[item->text] != name[matched]) {
                break;
            }

            matched++;
        }

        if (matched == length) {
            word = (Word){frame->items[i].x, frame->items[i].y, frame->items[i].color};
        }
    }

    return word;
}

static void choose(const char *row) {
    Word word = drawn_word(row);
    CHECK(word.x >= 0);
    click(word.x + 1, word.y + 1);
}

static bool may_choose(const char *row) {
    return drawn_word(row).color == theme_for(false)->text;
}

static bool is_red(void) {
    const Frame *frame = app_draw();

    for (size_t i = 0; i < frame->count; i++) {
        if (frame->items[i].x == 0 && frame->items[i].color == theme_for(false)->error) {
            return true;
        }
    }

    return false;
}

static void retype(const char *name) {
    app_command(COMMAND_SELECT_ALL);
    app_command(COMMAND_DELETE_LEFT);
    type(name);
}

static void test_menu(void) {
    fake_file("/project/a/one.txt", "1");
    fake_file("/project/b.txt", "b");
    start("/project");

    app_right_click(30, 500);
    CHECK(may_choose("New File") && may_choose("New Folder") && drawn_word("Rename").x < 0 && drawn_word("Delete").x < 0);
    CHECK(!app_over_text(app.left.x + 50, 100));
    click(700, 500);
    CHECK(drawn_word("New File").x < 0);

    app_right_click(30, 100);
    click(31, 101);
    type("new.c");
    CHECK(is_listed("new.c") && drawn_word("New File").x < 0);
    app_key(KEY_ESCAPE, 0);

    right_click("b.txt");
    CHECK(is_selected("b.txt") && tab_count() == 0 && may_choose("Rename") && may_choose("Delete"));
    CHECK(app_key(KEY_ESCAPE, 0) && drawn_word("Delete").x < 0 && is_selected("b.txt"));
    command_click("a");
    right_click("b.txt");
    CHECK(is_selected("a") && is_selected("b.txt") && !may_choose("Rename") && may_choose("Delete"));
    choose("Rename");
    CHECK(drawn_word("Delete").x >= 0);

    fake_answer(0);
    CHECK(app_key(KEY_UP, 0) && app_key(KEY_UP, 0) && app_key(KEY_DOWN, 0) && app_key(KEY_ENTER, 0));
    fake_finish_work();
    CHECK(!is_there("/project/a/one.txt") && !is_there("/project/b.txt") && drawn_word("Delete").x < 0);
    fake_file("/project/b.txt", "b");
    app_set_active(true);
    fake_finish_work();

    right_click("b.txt");
    app_resize(360, 100, 2);
    CHECK(drawn_word("Delete").x < 0);
    app_right_click(30, 90);
    app_key(KEY_UP, 0);
    CHECK(drawn_word("New Folder").x >= 0);
    app_set_active(false);
    CHECK(drawn_word("New Folder").x < 0);
    stop();
}

static void test_naming_files(void) {
    fake_icons("material-icons.json");
    fake_icons("more.json");
    fake_file("/project/a/one.txt", "1");
    fake_file("/project/b.txt", "b");
    start("/project");

    right_click("a");
    choose("New File");
    CHECK(is_listed("one.txt"));
    type("hello");
    CHECK(has_icon("hello", "file") && listed("hello").y > listed("a").y && listed("hello").y < listed("one.txt").y);
    CHECK(listed("hello").x == listed("one.txt").x && !is_there("/project/a/hello"));
    type(".c");
    CHECK(has_icon("hello.c", "c"));
    CHECK(app_cursor_box().y == listed("hello.c").y && app_over_text(listed("hello.c").x, listed("hello.c").y + 1));
    CHECK(app_key(KEY_ENTER, 0) && is_there("/project/a/hello.c"));
    CHECK(strcmp(current_path(), "/project/a/hello.c") == 0 && is_highlighted("hello.c"));
    type("int a;");
    CHECK(text_is("int a;"));

    static const char *const wrong[] = {"one.txt", " a", "a ", ".", "..", "x/y", " "};
    static const char *const right[] = {".gitignore", "a b", "...", ".env", "æ漢字"};
    right_click("one.txt");
    choose("New File");
    int files = fake.questions;

    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        retype(wrong[i]);
        CHECK(is_red() && app_key(KEY_ENTER, 0) && is_red());
    }

    for (size_t i = 0; i < sizeof right / sizeof *right; i++) {
        retype(right[i]);
        CHECK(!is_red());
    }

    app_mouse_down(listed("æ漢字").x, listed("æ漢字").y + 1, 1, false);
    app_command(COMMAND_CANCEL);
    app_mouse_drag(0, 0);
    app_mouse_up();
    right_click("one.txt");
    choose("New File");

    retype("late.txt");
    fake_file("/project/a/late.txt", "");
    app_set_active(false);
    app_set_active(true);
    fake_finish_work();
    CHECK(is_red() && listed("late.txt").x >= 0 && fake.questions == files);

    CHECK(app_key(KEY_ESCAPE, 0) && !is_red());
    app_right_click(30, 500);
    choose("New Folder");
    type("new");
    CHECK(has_icon("new", "arrow_right") && listed("new").y < listed("a").y);
    click(app.left.x + 50, 200);
    CHECK(!is_listed("new") && !is_there("/project/new"));
    app_right_click(30, 500);
    choose("New Folder");
    app_key(KEY_ENTER, 0);
    CHECK(app_key(KEY_ESCAPE, 0) && is_listed("a"));

    app_right_click(30, 500);
    choose("New Folder");
    size_t open = tab_count();
    click_name("b.txt");
    CHECK(tab_count() == open);

    app_right_click(30, 500);
    choose("New Folder");
    type("new");
    app_key(KEY_ENTER, 0);
    CHECK(platform_is_folder("/project/new") && is_selected("new"));
    app_key('z', MODIFIER_COMMAND);
    CHECK(!platform_is_folder("/project/new"));

    fake.changes_fail = true;
    app_right_click(30, 500);
    choose("New Folder");
    type("no");
    app_key(KEY_ENTER, 0);
    CHECK(strstr(fake.last_question, "Couldn’t create “no”") && is_listed("no"));
    fake.changes_fail = false;

    app_key(KEY_ESCAPE, 0);
    right_click("one.txt");
    choose("New File");
    type("lost");
    platform_delete("/project/a/one.txt");
    platform_delete("/project/a/late.txt");
    platform_delete("/project/a/hello.c");
    app_set_active(true);
    fake_finish_work();
    CHECK(!is_listed("lost") && !is_listed("a"));
    type("x");
    CHECK(text_is("xint a;") || text_is("int a;x"));
    stop();
    stop_file_icons();
}

static void test_renaming_files(void) {
    fake_file("/project/a/one.txt", "1");
    fake_file("/project/b.txt", "b");
    start("/project");
    click_name("a");
    app_open("/project/a/one.txt");
    type("my ");

    right_click("one.txt");
    choose("Rename");
    type("two");
    CHECK(is_listed("two.txt") && app_key(KEY_ENTER, 0) && is_there("/project/a/two.txt"));
    CHECK(!is_there("/project/a/one.txt") && strcmp(current_path(), "/project/a/two.txt") == 0 && fake.modified);
    CHECK(text_is("my 1") && is_selected("two.txt"));

    command_click("two.txt");
    command_click("a");
    CHECK(app_key(KEY_ENTER, 0) && app_key(KEY_ENTER, 0) && is_selected("a") && !is_red());
    app_key(KEY_ENTER, 0);
    type("zoo");
    app_key(KEY_ENTER, 0);
    CHECK(is_there("/project/zoo/two.txt") && is_listed("two.txt") && is_selected("zoo"));
    CHECK(strcmp(current_path(), "/project/zoo/two.txt") == 0);
    app_key(KEY_ENTER, 0);
    type("b.txt");
    CHECK(is_red() && app_key(KEY_ENTER, 0) && is_there("/project/zoo"));
    app_key(KEY_ESCAPE, 0);
    app_key('z', MODIFIER_COMMAND);
    app_key('z', MODIFIER_COMMAND);
    CHECK(is_there("/project/a/one.txt") && strcmp(current_path(), "/project/a/one.txt") == 0 && text_is("my 1"));
    stop();
}

static bool is_drop_shown(void) {
    const Frame *frame = app_draw();

    for (size_t i = 0; i < frame->count; i++) {
        if (frame->items[i].x == 0 && frame->items[i].color == ((theme_for(false)->accent & 0xFFFFFF00) | 0x30)) {
            return true;
        }
    }

    return false;
}

static void drag_name(const char *name, float x, float y) {
    Word word = listed(name);
    CHECK(word.x >= 0);
    app_mouse_move(word.x + 1, word.y + 1);
    app_mouse_down(word.x + 1, word.y + 1, 1, false);
    app_mouse_drag(word.x + 20, word.y + 10);
    app_mouse_drag(x, y);
}

static void test_dragging_files(void) {
    fake_file("/project/a/one.txt", "1");
    fake_file("/project/b/deep/two.txt", "2");
    fake_file("/project/c.txt", "c");
    fake_file("/project/d.txt", "d");
    start("/project");

    Word word = listed("a");
    app_mouse_down(word.x + 1, word.y + 1, 1, false);
    CHECK(!is_listed("one.txt"));
    app_mouse_drag(word.x + 2, word.y + 2);
    app_mouse_up();
    CHECK(is_listed("one.txt"));

    word = listed("one.txt");
    drag_name("c.txt", word.x, word.y + 1);
    CHECK(is_drop_shown() && is_selected("c.txt") && tab_count() == 0);
    app_mouse_up();
    CHECK(!is_drop_shown() && is_there("/project/a/c.txt") && !is_there("/project/c.txt") && is_selected("c.txt"));
    app_key('z', MODIFIER_COMMAND);
    CHECK(is_there("/project/c.txt"));

    command_click("d.txt");
    word = listed("b");
    drag_name("c.txt", word.x, word.y + 1);
    app_mouse_up();
    CHECK(is_there("/project/b/c.txt") && is_there("/project/b/d.txt") && is_listed("deep"));

    drag_name("c.txt", 30, 550);
    app_mouse_up();
    CHECK(is_there("/project/c.txt") && is_there("/project/d.txt"));

    drag_name("c.txt", 700, 300);
    CHECK(!is_drop_shown());
    app_mouse_up();
    drag_name("c.txt", 30, 550);
    CHECK(!is_drop_shown());
    app_mouse_up();
    word = listed("deep");
    drag_name("b", word.x, word.y + 1);
    CHECK(!is_drop_shown());
    app_mouse_up();
    CHECK(is_there("/project/c.txt") && is_there("/project/b/deep") && fake.questions == 0);

    word = listed("a");
    drag_name("c.txt", word.x, word.y + 1);
    CHECK(app_key(KEY_ESCAPE, 0) && !is_drop_shown());
    app_mouse_up();
    CHECK(is_there("/project/c.txt"));

    word = listed("deep");
    drag_name("c.txt", word.x, word.y + 1);
    fake_wait(1);
    CHECK(is_listed("two.txt"));
    word = listed("two.txt");
    app_mouse_drag(word.x, word.y + 1);
    app_mouse_up();
    CHECK(is_there("/project/b/deep/c.txt"));
    stop();
}

static void test_sidebar_shortcuts(void) {
    fake_file("/project/a/one.txt", "1");
    fake_file("/project/b.txt", "b");
    start(NULL);
    CHECK(!app_allows(COMMAND_SIDEBAR));
    app_open("/project");

    app_key('e', MODIFIER_COMMAND | MODIFIER_SHIFT);
    CHECK(is_selected("a"));
    app_open("/project/b.txt");
    app_key('e', MODIFIER_COMMAND | MODIFIER_SHIFT);
    app_key('e', MODIFIER_COMMAND | MODIFIER_SHIFT);
    CHECK(!is_selected("b.txt"));
    app_key('e', MODIFIER_COMMAND | MODIFIER_SHIFT);
    CHECK(is_selected("b.txt") && app_key('d', MODIFIER_COMMAND));
    fake_finish_work();
    CHECK(is_there("/project/b copy.txt"));
    app_key(KEY_ESCAPE, 0);

    run_action("sidebar: undo");
    CHECK(!is_there("/project/b copy.txt"));
    run_action("sidebar: redo");
    CHECK(is_there("/project/b copy.txt"));
    app_key(KEY_ESCAPE, 0);
    run_action("sidebar: new file");
    type("new.txt");
    app_key(KEY_ENTER, 0);
    CHECK(strcmp(current_path(), "/project/new.txt") == 0);
    stop();
}

static bool is_grey(const char *name) {
    return listed(name).color == theme_for(false)->muted;
}

static void test_ignored(void) {
    fake_file("/project/out/a.o", "");
    fake_file("/project/out/deep/b.o", "");
    fake_file("/project/main.c", "int main;\n");
    fake_file("/project/.gitignore", "/out\n");
    fake.ignored = "./out";
    start("/project");

    CHECK(is_listed("out") && !is_grey("out") && fake.filters == 0);
    fake_finish_work();
    CHECK(is_grey("out") && is_listed("main.c") && !is_grey("main.c") && has_icon("out", "arrow_right"));

    click_name("out");
    CHECK(is_grey("a.o") && is_grey("deep"));

    click_name("a.o");
    CHECK(strcmp(current_path(), "/project/out/a.o") == 0 && is_highlighted("a.o") && is_grey("a.o"));
    fake_finish_work();
    CHECK(is_grey("a.o") && is_grey("deep") && !is_grey("main.c"));

    fake.ignored = "./main.c";
    app_set_active(true);
    CHECK(is_grey("out") && !is_grey("main.c"));
    fake_finish_work();
    CHECK(!is_grey("out") && !is_grey("a.o") && is_grey("main.c"));

    fake.ignored = "./out";
    app_set_active(true);
    click_name("out");
    fake_finish_work();
    CHECK(is_grey("out") && !is_grey("main.c") && !is_listed("a.o"));

    app_set_active(true);
    fake_file("/other/out/a.o", "");
    fake_answer(DONT_SAVE);
    app_open("/other");
    CHECK(!is_grey("out"));
    fake_finish_work();
    CHECK(is_grey("out"));
    app_set_active(true);
    run_action("workspace: close");
    fake_finish_work();
    CHECK(app.left.x == 0);

    fake.programs_missing = true;
    app_open("/project");
    int filters = fake.filters;
    fake_finish_work();
    CHECK(is_listed("out") && !is_grey("out") && fake.filters == filters);
    stop();
}

static void test_git_states(void) {
    const Theme *theme = theme_for(false);
    fake_file("/project/src/a.c", "a");
    fake_file("/project/new.c", "");
    fake_file("/project/same.c", "");
    fake_file("/project/out/a.o", "");
    fake.ignored = "./out";
    fake.git_folder = "/repository/.git/worktrees/project";
    fake.status = "? new.c\n1 .M N... 1 1 1 a b src/a.c\n";
    start("/project");
    CHECK(listed("new.c").color == theme->file_name);
    fake_wait(5);
    CHECK(listed("new.c").color == theme->added && listed("same.c").color == theme->file_name);
    CHECK(listed("src").color == theme->changed);

    click_name("new.c");
    CHECK(is_highlighted("new.c") && listed("new.c").color == theme->added);
    click_name("src");
    fake_wait(5);
    CHECK(listed("a.c").color == theme->changed);

    int lists = fake.lists;
    fake.status = "u UU N... 1 1 1 1 a b c src/a.c\n";
    fake_change("/repository/.git/worktrees/project/logs");
    fake_wait(5);
    CHECK(listed("new.c").color == theme->added);
    fake_change("/repository/.git/worktrees/project");
    fake_wait(5);
    CHECK(listed("new.c").color == theme->text && listed("src").color == theme->error && fake.lists == lists);
    click_name("src");
    fake_wait(5);

    fake.status = "";
    fake_change("/project/out/deep");
    fake_wait(5);
    CHECK(listed("src").color == theme->error);
    fake_change("/project/src");
    fake_wait(5);
    CHECK(listed("src").color == theme->text && fake.lists == lists);

    fake.status = "u UU N... 1 1 1 1 a b c src/a.c\n";
    fake_file("/project/out/inner/.git/HEAD", "1");
    fake_change("/project/out/inner/.git");
    fake_wait(5);
    CHECK(listed("src").color == theme->text);
    fake.status = "";

    // Git gives the shared part of a split index a new time when it only reads it.
    static const char *const places[] = {"/repository/.git/worktrees/project", "/project/src/inner/.git"};

    for (size_t i = 0; i < sizeof places / sizeof *places; i++) {
        char index[64];
        char shared[64];
        snprintf(index, sizeof index, "%s/index", places[i]);
        snprintf(shared, sizeof shared, "%s/sharedindex.a", places[i]);
        fake_file(index, "1");
        fake_file(shared, "1");
        fake_change(places[i]);
        fake_wait(5);
        fake.status = "u UU N... 1 1 1 1 a b c src/a.c\n";
        fake_file(shared, "1");
        fake_change(places[i]);
        fake_wait(5);
        CHECK(listed("src").color == theme->text);
        fake_file(index, "1");
        fake_change(places[i]);
        fake_wait(5);
        CHECK(listed("src").color == theme->error);
        fake.status = "";
    }

    stop();
}

// Also finds the mark for lines that are gone above this one.
static uint32_t bar_at(size_t line) {
    const Frame *frame = app_draw();
    float height = app.left.view.font.line_height;
    float y = app.left.y + view_line_top(&app.left.view, line);
    uint32_t color = 0;

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];
        bool bar = item->width == 4 && item->y <= y + 1 && item->y + item->height >= y + height - 1;
        bool gap = item->width == 10 && item->y < y && item->y + item->height > y;
        color = item->x == app.left.x && item->text_length == 0 && (bar || gap) ? item->color : color;
    }

    return color;
}

static size_t count_map(uint32_t color) {
    const Frame *frame = app_draw();
    size_t count = 0;

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];
        count += item->x == app.width - SCROLLBAR_WIDTH && item->width == 3 && item->color == color;
    }

    return count;
}

static void test_line_marks(void) {
    const Theme *theme = theme_for(false);
    fake_file("/project/a.txt", "one\ntwo\nthree\nfour\n");
    fake_file("/project/b.txt", "one\n");
    fake.committed = "one\nTWO\nthree\ngone\nfour\n";
    start("/project");
    click_name("a.txt");
    app_draw();
    fake_finish_work();
    CHECK(bar_at(0) == 0 && bar_at(1) == theme->changed && bar_at(2) == 0 && bar_at(3) == theme->deleted);

    // There is no map while all of the text fits.
    app_command(COMMAND_DOCUMENT_START);
    type("new\n");
    app_draw();
    fake_finish_work();
    CHECK(bar_at(0) == theme->added && bar_at(1) == 0 && bar_at(2) == theme->changed && bar_at(4) == theme->deleted);
    CHECK(count_map(theme->added) == 0);
    app_command(COMMAND_UNDO);
    app_draw();
    fake_finish_work();
    CHECK(bar_at(0) == 0 && bar_at(1) == theme->changed);

    fake.committed = "";
    click_name("b.txt");
    CHECK(bar_at(0) == 0);
    fake_finish_work();
    CHECK(bar_at(0) == theme->added);

    fake.committed = "one\n";
    fake_change("/project/.git");
    fake_wait(5);
    CHECK(bar_at(0) == 0);
    fake_change("/project/.git");
    fake.committed = "";
    fake_change("/project/.git");
    fake_wait(5);
    CHECK(bar_at(0) == theme->added);

    fake.committed = NULL;
    app_set_active(true);
    fake_wait(5);
    CHECK(bar_at(0) == 0);

    enum { LINES = 1000 };
    static char text[LINES * 6];
    static char old[LINES * 6];
    size_t length = 0;

    for (int i = 0; i < LINES; i++) {
        length += (size_t)snprintf(text + length, sizeof text - length, "%d\n", i);
    }

    snprintf(old, sizeof old, "0\n%s", text + 4);
    old[strlen(old) - 4] = 'x';
    fake_file("/project/long.txt", text);
    fake.committed = old;
    app_open("/project/long.txt");
    app_draw();
    fake_wait(5);
    CHECK(bar_at(1) == theme->added && count_map(theme->added) == 1 && count_map(theme->changed) == 1);
    app_command(COMMAND_DOCUMENT_END);
    CHECK(bar_at(LINES - 1) == theme->changed && count_map(theme->added) == 1);

    // The marks can be ready after their tab has closed.
    type("x");
    app_draw();
    fake_answer(DONT_SAVE);
    CHECK(app_close_tab());
    fake_finish_work();
    stop();
}

// Git is done at once, but Swan is too busy to start it and to show its answer.
static void answer_late(void) {
    fake.busy = true;
    fake_wait(10);
    fake.busy = false;
    fake.show_seconds = 10;
    fake_finish_work();
    fake.show_seconds = 0;
}

static void test_waiting_for_git(void) {
    fake_file("/project/out.o", "");
    start("/project");

    answer_late();
    CHECK(!is_grey("out.o"));
    fake.ignored = "./out.o";
    fake_change("/project/.git");
    fake_wait(1.1);
    CHECK(is_grey("out.o"));

    int filters = fake.filters;
    fake.filter_seconds = 1;
    app_set_active(true);
    fake_finish_work();
    fake.filter_seconds = 0;
    double took = fake.filters - filters;
    filters = fake.filters;
    fake.ignored = NULL;
    fake_change("/project/.git");
    fake_wait(2 * took - 0.1);
    CHECK(took > 1 && fake.filters == filters && is_grey("out.o"));
    fake_wait(0.2);
    CHECK(fake.filters > filters && !is_grey("out.o"));

    fake.ignored = "./out.o";
    fake_change("/project/.git");
    fake_wait(0.8);
    CHECK(!is_grey("out.o"));
    fake_wait(0.3);
    CHECK(is_grey("out.o"));

    fake_file("/project/new.txt", "a new line\n");
    run_action("git: show changes");
    answer_late();
    CHECK(current_listing() && !shows("a new line"));
    fake.fresh = "new.txt\n";
    fake_change("/project/.git");
    fake_wait(1.1);
    CHECK(shows("a new line"));

    filters = fake.filters;
    fake.filter_seconds = 1;
    run_action("git: show changes");
    fake_finish_work();
    fake.filter_seconds = 0;
    took = fake.filters - filters;
    fake.fresh = NULL;
    fake_change("/project/.git");
    fake_wait(2 * took - 0.1);
    CHECK(took > 1 && shows("a new line"));
    fake_wait(0.2);
    CHECK(!shows("a new line"));
    stop();
}

static void test_saving_ignore_rules(void) {
    fake_file("/project/out.o", "");
    fake_file("/project/.gitignore", "");
    start("/project");
    click_name(".gitignore");
    fake_finish_work();
    CHECK(!is_grey("out.o"));
    type("*.o");
    fake.ignored = "./out.o";
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(is_grey("out.o"));
    stop();
}

static void test_watching(void) {
    fake_file("/project/a/b/deep.txt", "");
    fake_file("/project/a/one.txt", "");
    fake_file("/project/out.o", "");
    start("/project/a/one.txt");
    CHECK(!fake.watched[0]);
    app_open("/project");
    CHECK(strcmp(fake.watched, "/project") == 0);
    fake_wait(5);

    app_set_active(false);
    fake_file("/project/new.txt", "");
    fake.ignored = "./out.o";
    CHECK(!is_listed("new.txt"));
    fake_change("/project");
    fake_wait(0.01);
    CHECK(is_listed("new.txt") && is_grey("out.o") && !is_grey("new.txt"));

    int lists = fake.lists;

    for (int i = 0; i < 200; i++) {
        fake_change("/project");
        fake_wait(0.01);
    }

    CHECK(fake.lists - lists >= 1 && fake.lists - lists <= 3);
    fake_file("/project/last.txt", "");
    fake_change("/project");
    fake_wait(1.1);
    CHECK(is_listed("last.txt"));

    fake_wait(5);
    lists = fake.lists;
    int filters = fake.filters;
    fake_change("/project/.git/objects/00");
    fake_change("/project/a/.git/info");
    fake_wait(5);
    CHECK(fake.lists == lists && fake.filters == filters);

    fake_change("/project/a");
    fake_change("/project/a/b");
    fake_change("/project/.git");
    fake_wait(5);
    CHECK(fake.lists == lists && fake.filters > filters);
    filters = fake.filters;
    CHECK(fake.lists == lists && fake.filters == filters);
    fake_change("/project/.git/info");
    fake_wait(1);
    CHECK(fake.lists == lists + 1 && fake.filters > filters);

    click_name("a");
    fake_file("/project/a/two.txt", "");
    fake_change("/project/a");
    fake_wait(1);
    CHECK(is_listed("two.txt"));

    fake_change("/project");
    run_action("workspace: close");
    CHECK(!fake.watched[0]);
    fake_wait(1);
    CHECK(app.left.x == 0 && !is_listed("a"));
    app_open("/project");
    fake_file("/project/again.txt", "");
    fake_change("/project");
    fake_wait(1);
    CHECK(is_listed("again.txt"));
    fake_change("/project");
    stop();
}

static void test_refreshing_in_background(void) {
    fake_file("/project/a/one.txt", "");
    fake_file("/project/b.txt", "b");
    fake_file("/project/old.o", "");
    fake.ignored = "./old.o";
    start("/project");
    fake_wait(5);
    CHECK(is_grey("old.o"));

    int lists = fake.lists;
    fake.busy = true;
    fake_file("/project/new.txt", "");
    fake_change("/project");
    fake_wait(2);
    app_set_active(true);
    CHECK(fake.lists == lists && !is_listed("new.txt") && is_listed("b.txt"));

    click_name("b.txt");
    app_command(COMMAND_SIDEBAR);
    CHECK(is_selected("b.txt"));
    fake.busy = false;
    fake_wait(0.01);
    CHECK(is_listed("new.txt") && is_grey("old.o") && !is_grey("new.txt"));
    CHECK(is_selected("b.txt") && !is_selected("new.txt"));

    fake_wait(5);
    fake.busy = true;
    fake_file("/project/newer.txt", "");
    fake_change("/project");
    fake_wait(2);
    click_name("a");
    CHECK(is_listed("one.txt"));
    fake.busy = false;
    fake_wait(0.01);
    CHECK(is_listed("one.txt") && is_listed("newer.txt"));

    // The rows of a workspace that is gone never show in another one.
    fake.busy = true;
    fake_file("/other/c.txt", "");
    fake_change("/project");
    fake_wait(2);
    app_open("/other");
    fake.busy = false;
    fake_wait(2);
    CHECK(is_listed("c.txt") && !is_listed("newer.txt"));
    fake.busy = true;
    fake_change("/other");
    fake_wait(2);
    run_action("workspace: close");
    fake.busy = false;
    fake_wait(2);
    CHECK(!is_listed("c.txt"));
    stop();
}

static void add_late_file(void) {
    fake_file("/project/late.txt", "");
    app_set_active(false);
    app_set_active(true);
}

static void make_file(void) {
    right_click("b.txt");
    choose("New File");
    type("made.txt");
    CHECK(app_key(KEY_ENTER, 0));
}

static void name_in_early_copy(void) {
    app_set_active(true);

    while (!is_listed("deep")) {
        CHECK(fake_finish_one());
    }

    click_name("deep");
    right_click("inside.txt");
    choose("New File");
    type("ne");
}

static void test_opening_early_copy(void) {
    fake_file("/project/a/deep/inside.txt", "1");
    fake_file("/project/b/", "");
    start("/project");
    click_name("b");
    click_name("a");
    click_name("deep");
    app_command(COMMAND_COPY);
    click_name("a");
    app_key(KEY_ESCAPE, 0);
    command_click("b");
    fake_wait(5);
    app_command(COMMAND_PASTE);
    fake.before_shown = name_in_early_copy;
    CHECK(fake_finish_one() && is_listed("inside.txt"));
    type("w.txt");
    app_key(KEY_ENTER, 0);
    CHECK(is_there("/project/b/deep/new.txt"));
    stop();
}

static void test_quitting_during_changes(void) {
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    start("/project");
    command_click("a.txt");
    fake.busy = true;
    app_key('d', MODIFIER_COMMAND);
    fake_wait(1);
    CHECK(progress() > 0 && progress() < 1);
    CHECK(!app_may_close() && !fake.quit && !is_there("/project/a copy.txt"));
    fake.busy = false;
    fake_wait(1);
    CHECK(fake.quit && is_there("/project/a copy.txt") && progress() == 0);

    fake.quit = false;
    app_key(KEY_ESCAPE, 0);
    command_click("b.txt");
    fake.busy = true;
    fake_answer(0);
    app_command(COMMAND_DELETE_LINE_LEFT);
    CHECK(!app_may_close() && !fake.quit && is_there("/project/b.txt"));
    fake.busy = false;
    fake_wait(1);
    CHECK(fake.quit && !is_there("/project/b.txt"));
    stop();
}

static void finish_behind_question(void) {
    fake.busy = false;
    fake_wait(1);
    CHECK(!fake.quit && is_there("/project/a copy.txt"));
}

static void quit_during_copy(void) {
    app_key(KEY_ESCAPE, 0);
    command_click("a.txt");
    fake.busy = true;
    app_key('d', MODIFIER_COMMAND);
    CHECK(!app_may_close() && !fake.quit);
}

static void test_quitting_much_later(void) {
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    fake_file("/other/c.txt", "c");
    start("/project");
    click_name("b.txt");
    type("my ");
    quit_during_copy();
    fake.while_asking = finish_behind_question;
    fake_answer(DONT_SAVE);
    CHECK(app_close_tab() && tab_count() == 0 && !fake.while_asking);
    fake_wait(1);
    CHECK(fake.quit);

    fake.quit = false;
    quit_during_copy();
    app_key(KEY_ESCAPE, 0);
    command_click("b.txt");
    fake.while_asking = finish_behind_question;
    fake_answer(1);
    app_command(COMMAND_DELETE_LINE_LEFT);
    CHECK(!fake.while_asking && is_there("/project/b.txt"));
    fake_wait(1);
    CHECK(fake.quit && progress() == 0);

    fake.quit = false;
    quit_during_copy();
    app_open("/other");
    fake.busy = false;
    fake_wait(1);
    CHECK(!fake.quit && strcmp(workspace_folder(), "/other") == 0 && is_there("/project/a copy 3.txt"));
    stop();
}

static void test_closing_during_changes(void) {
    fake_file("/project/a.txt", "a");
    fake_file("/project/b/", "");
    start("/project");
    click_name("a.txt");
    type("my ");
    fake_wait(5);
    fake.busy = true;
    app_command(COMMAND_SAVE);
    command_click("a.txt");
    app_command(COMMAND_CUT);
    app_key(KEY_ESCAPE, 0);
    command_click("b");
    app_command(COMMAND_PASTE);
    run_action("workspace: close");
    CHECK(workspace_folder() && is_there("/project/a.txt"));
    app_key('d', MODIFIER_COMMAND);
    fake.busy = false;
    CHECK(fake_finish_one());
    fake.busy = true;
    fake_wait(1);
    CHECK(!workspace_folder());
    fake.busy = false;
    fake_finish_work();
    CHECK(strcmp(fake_contents("/project/b/a.txt"), "my a") == 0 && !is_there("/project/a.txt"));

    app_open("/project");
    click_name("b");
    click_name("a.txt");
    command_click("a.txt");
    fake.changes_fail = true;
    app_key('d', MODIFIER_COMMAND);
    run_action("workspace: close");
    CHECK(!workspace_folder());
    fake_finish_work();
    CHECK(strstr(fake.last_question, "Couldn’t copy “a.txt”"));
    stop();
}

static void test_cancelled_quit(void) {
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    fake_file("/project/c.txt", "c");
    fake_file("/other/o.txt", "o");
    start("/project");
    click_name("c.txt");
    type("my ");
    click_name("b.txt");
    type("my ");
    fake_wait(5);
    fake.busy = true;
    app_command(COMMAND_SAVE);
    CHECK(!app_may_close());
    quit_during_copy();
    fake.busy = false;
    int questions = fake.questions;
    CHECK(fake_finish_one() && fake.questions == questions && !is_there("/project/a copy.txt"));
    fake_answer(CANCEL);
    app_open("/other");
    CHECK(fake.questions == questions + 1 && strcmp(workspace_folder(), "/project") == 0);
    fake_wait(5);
    CHECK(!fake.quit && fake.questions == questions + 1 && is_there("/project/a copy.txt"));
    CHECK(is_modified(tab_of("/project/c.txt")) && strstr(fake_contents("/recovery/1"), "my c"));

    quit_during_copy();
    fake_answer(CANCEL);
    fake.busy = false;
    fake_wait(1);
    CHECK(!fake.quit && fake.questions == questions + 2 && is_there("/project/a copy 2.txt"));
    click_name("c.txt");
    quit_during_copy();
    fake_answer(DONT_SAVE);
    fake.busy = false;
    fake_wait(1);
    CHECK(fake.quit && fake.questions == questions + 3 && app_may_close());
    stop();
}

static void close_behind_question(void) {
    run_action("workspace: close");
    fake.busy = false;
    fake_wait(1);
    CHECK(workspace_folder());
}

static void test_closing_behind_question(void) {
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    start("/project");
    command_click("a.txt");
    fake.busy = true;
    app_key('d', MODIFIER_COMMAND);
    app_key(KEY_ESCAPE, 0);
    command_click("b.txt");
    fake.while_asking = close_behind_question;
    fake_answer(0);
    app_command(COMMAND_DELETE_LINE_LEFT);
    fake.busy = true;
    fake_wait(0);
    CHECK(!workspace_folder() && is_there("/project/b.txt"));
    fake.busy = false;
    fake_wait(1);
    CHECK(!is_there("/project/b.txt") && is_there("/project/a copy.txt"));
    stop();
}

static void delete_a(void) {
    app_key(KEY_ESCAPE, 0);
    command_click("a.txt");
    fake.busy = true;
    fake_answer(0);
    app_command(COMMAND_DELETE_LINE_LEFT);
    app_key(KEY_ESCAPE, 0);
}

static void test_saving_during_deletion(void) {
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    start("/project");
    click_name("a.txt");
    type("my ");
    delete_a();
    app_command(COMMAND_SAVE);
    run_action("workspace: close");
    fake_wait(5);
    CHECK(workspace_folder() && strcmp(fake_contents("/project/a.txt"), "a") == 0);
    fake.busy = false;
    fake_finish_work();
    CHECK(!workspace_folder() && strcmp(fake_contents("/project/a.txt"), "my a") == 0);

    app_open("/project");
    click_name("a.txt");
    delete_a();
    app_command(COMMAND_SAVE);
    fake.writes_fail = true;
    fake.busy = false;
    fake_wait(5);
    CHECK(!is_there("/project/a.txt") && strstr(fake.last_question, "Couldn’t save"));
    CHECK(tab_count() == 1 && fake.modified && current_tab()->recovery_on_disk);
    fake.writes_fail = false;

    app_command(COMMAND_SAVE);
    fake_wait(5);
    CHECK(strcmp(fake_contents("/project/a.txt"), "my a") == 0 && !fake.modified);
    app_close_tab();
    click_name("b.txt");
    type("my ");
    delete_a();
    fake_choose("/project/a.txt");
    app_command(COMMAND_SAVE_AS);
    fake.busy = false;
    fake_wait(5);
    CHECK(strcmp(fake_contents("/project/a.txt"), "my b") == 0 && !fake.modified);
    stop();
}

static void test_refused_save_during_deletion(void) {
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    start("/project");
    click_name("b.txt");
    type("my ");
    click_name("a.txt");
    type("my ");
    fake_rewrite("/project/b.txt", "theirs");
    delete_a();
    fake_answer(SAVE);
    fake_answer(1);
    run_action("workspace: close");
    CHECK(strstr(fake.last_question, "changed on disk"));
    fake.busy = false;
    fake_wait(1);
    CHECK(workspace_folder() && tab_of("/project/a.txt") && tab_of("/project/b.txt"));
    CHECK(strcmp(fake_contents("/project/a.txt"), "my a") == 0);
    CHECK(strcmp(fake_contents("/project/b.txt"), "theirs") == 0);
    stop();
}

static void quit_behind_message(void) {
    CHECK(strstr(fake.last_question, "Couldn’t save") && !app_may_close());
}

static void test_quitting_behind_failed_save(void) {
    fake_file("/project/a.txt", "a");
    start("/project");
    click_name("a.txt");
    type("my ");
    fake.writes_fail = true;
    fake.while_asking = quit_behind_message;
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(!fake.quit);
    fake_answer(DONT_SAVE);
    fake_wait(1);
    CHECK(strstr(fake.last_question, "Save changes") && fake.quit);
    stop();
}

static void finish_deletion(void) {
    fake.busy = false;
    fake_wait(1);
    CHECK(!is_there("/project/a.txt") && tab_of("/project/b.txt") && tab_count() > 1);
}

static void open_during_question(void) {
    app_open("/project/c.txt");
    type("my ");
    finish_deletion();
}

static void test_deleting_behind_question(void) {
    static const char *const actions[] = {"workspace: close", "workspace: reload"};

    for (int i = 0; i < 4; i++) {
        fake_file("/project/a.txt", "a");
        fake_file("/project/b.txt", "b");
        fake_file("/project/c.txt", "c");
        start("/project");
        click_name("b.txt");
        click_name("a.txt");
        type("my ");
        delete_a();
        fake.while_asking = finish_deletion;

        if (i == 0) {
            fake_answer(SAVE);
            app_close_tab();
        } else if (i == 1) {
            fake_choose("/project/new.txt");
            app_command(COMMAND_SAVE_AS);
            finish_deletion();
        } else {
            fake.while_asking = i == 3 ? open_during_question : finish_deletion;
            fake_answer(i == 3 ? DONT_SAVE : SAVE);
            run_action(actions[i - 2]);
        }

        fake_wait(1);
        const char *path = i == 1 ? "/project/new.txt" : "/project/a.txt";
        CHECK(i == 3 ? !is_there(path) : strcmp(fake_contents(path), "my a") == 0);
        CHECK(i != 3 || is_modified(tab_of("/project/c.txt")));
        CHECK(!fake.quit && tab_count() == (i == 0 ? 1 : i == 2 ? 0 : 2));
        fake.while_asking = NULL;
        stop();
    }
}

static void test_closing_several_during_save(void) {
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    start("/project");
    fake.busy = true;

    for (int i = 0; i < 2; i++) {
        click_name(i == 0 ? "a.txt" : "b.txt");
        type("my ");
        app_command(COMMAND_SAVE);
    }

    app_close_tab();
    click_name("a.txt");
    app_close_tab();
    CHECK(tab_count() == 2);
    fake.busy = false;
    fake_finish_work();
    CHECK(tab_count() == 0 && strcmp(fake_contents("/project/a.txt"), "my a") == 0);
    stop();
}

static void test_changes_behind_waiting_one(void) {
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    start("/project");
    click_name("a.txt");
    type("my ");
    fake.busy = true;
    app_command(COMMAND_SAVE);
    right_click("a.txt");
    choose("Rename");
    type("c");
    app_key(KEY_ENTER, 0);
    right_click("b.txt");
    choose("Rename");
    type("d");
    app_key(KEY_ENTER, 0);
    CHECK(is_there("/project/a.txt") && is_there("/project/d.txt"));
    fake.busy = false;
    fake_wait(1);
    CHECK(strcmp(fake_contents("/project/c.txt"), "my a") == 0 && !is_there("/project/a.txt"));
    stop();
}

static void test_typing_during_deletion(void) {
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    fake_file("/other/o.txt", "o");
    start("/project");
    click_name("a.txt");
    type("my ");
    delete_a();
    CHECK(strstr(fake.last_detail, "Unsaved changes will be lost."));
    type("new ");
    fake.busy = false;
    fake_wait(5);
    CHECK(!is_there("/project/a.txt") && tab_count() == 1 && fake.modified);
    CHECK(strstr(fake_contents(current_tab()->recovery_path), "my new a"));
    app_command(COMMAND_SAVE);
    fake_wait(5);
    CHECK(strcmp(fake_contents("/project/a.txt"), "my new a") == 0 && !fake.modified);

    delete_a();
    fake_choose("/other/kept.txt");
    app_command(COMMAND_SAVE_AS);
    fake.writes_fail = true;
    fake.newest_first = true;
    fake.busy = false;
    fake_wait(5);
    CHECK(!is_there("/project/a.txt") && tab_count() == 1 && fake.modified);
    CHECK(strcmp(current_path(), "/other/kept.txt") == 0);
    CHECK(strstr(fake_contents(current_tab()->recovery_path), "my new a"));
    stop();
}

static void test_renaming_during_save(void) {
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    start("/project");
    click_name("a.txt");
    type("my ");
    fake.busy = true;
    fake_choose("/project/new.txt");
    app_command(COMMAND_SAVE_AS);
    right_click("b.txt");
    choose("Rename");
    type("new");
    app_key(KEY_ENTER, 0);
    fake.busy = false;
    fake_wait(1);
    CHECK(strcmp(fake_contents("/project/new.txt"), "my a") == 0 && strcmp(fake_contents("/project/b.txt"), "b") == 0);
    CHECK(strstr(fake.last_detail, "The name is already taken."));
    stop();
}

static void test_changes_during_copy(void) {
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    start("/project");
    command_click("b.txt");
    app_key('d', MODIFIER_COMMAND);
    fake_finish_work();
    app_key(KEY_ESCAPE, 0);

    command_click("a.txt");
    app_key('d', MODIFIER_COMMAND);
    app_key('d', MODIFIER_COMMAND);
    app_key('z', MODIFIER_COMMAND);
    CHECK(is_there("/project/b copy.txt"));
    fake_finish_work();
    CHECK(is_there("/project/a copy.txt") && is_there("/project/a copy 2.txt") && fake.questions == 0);
    app_key('z', MODIFIER_COMMAND);
    app_key('z', MODIFIER_COMMAND);
    CHECK(!is_there("/project/a copy.txt") && !is_there("/project/a copy 2.txt") && is_there("/project/b copy.txt"));

    fake_wait(5);
    app_key(KEY_ESCAPE, 0);
    command_click("b.txt");
    app_key('d', MODIFIER_COMMAND);
    CHECK(fake_finish_one());
    app_key('z', MODIFIER_COMMAND);
    fake_finish_work();
    CHECK(is_selected("b.txt"));
    stop();
}

static void test_changes_before_shown(void) {
    fake_file("/project/b.txt", "b");
    start("/project");
    fake_wait(5);

    app_set_active(false);
    app_set_active(true);
    fake.before_shown = add_late_file;
    CHECK(fake_finish_one() && !fake.before_shown && !is_listed("late.txt"));
    fake_wait(2);
    CHECK(is_listed("late.txt"));

    // What was read before the user made a file never hides it.
    app_set_active(false);
    app_set_active(true);
    fake.before_shown = make_file;
    CHECK(fake_finish_one() && !fake.before_shown && is_listed("made.txt"));
    fake_finish_work();
    CHECK(is_listed("made.txt") && is_listed("late.txt"));

    // Git answers while the folder is being read.
    fake_wait(5);
    fake.ignored = "./b.txt";
    fake_change("/project/.git");
    fake.busy = true;
    fake_wait(2);
    app_set_active(false);
    app_set_active(true);
    fake.busy = false;
    int lists = fake.lists;

    while (!is_grey("b.txt")) {
        CHECK(fake_finish_one());
    }

    CHECK(fake.lists == lists);

    while (fake.lists == lists) {
        CHECK(fake_finish_one());
    }

    CHECK(is_grey("b.txt"));
    stop();
}

// In a huge folder, reading it again would hold up the window.
static void test_own_changes_without_reading(void) {
    fake_file("/project/a/one.txt", "1");
    fake_file("/project/b.txt", "b");
    fake_file("/project/d.txt", "d");
    start("/project");
    click_name("a");
    fake_wait(5);
    int lists = fake.lists;

    right_click("b.txt");
    choose("New File");
    type("c.txt");
    app_key(KEY_ENTER, 0);
    CHECK(is_above("b.txt", "c.txt") && is_above("c.txt", "d.txt") && is_highlighted("c.txt"));
    run_action("sidebar: undo");
    CHECK(!is_listed("c.txt"));
    run_action("sidebar: redo");
    CHECK(is_above("b.txt", "c.txt") && is_above("c.txt", "d.txt") && is_selected("c.txt"));

    app_key(KEY_ESCAPE, 0);
    command_click("d.txt");
    app_command(COMMAND_CUT);
    app_key(KEY_ESCAPE, 0);
    command_click("one.txt");
    app_command(COMMAND_PASTE);
    CHECK(is_above("a", "d.txt") && is_above("d.txt", "one.txt") && is_selected("d.txt") && !is_selected("one.txt"));
    app_key('z', MODIFIER_COMMAND);
    CHECK(is_above("c.txt", "d.txt") && is_selected("d.txt"));
    CHECK(fake.lists == lists);

    // Another program has deleted a folder that still shows, and a file takes its name.
    platform_delete("/project/a/one.txt");
    app_key(KEY_ESCAPE, 0);
    CHECK(is_listed("one.txt"));
    right_click("b.txt");
    choose("New File");
    type("a");
    app_key(KEY_ENTER, 0);
    CHECK(!is_listed("one.txt") && is_above("a", "b.txt") && fake.lists == lists);
    fake_wait(5);
    CHECK(fake.lists > lists && is_above("a", "b.txt") && is_above("c.txt", "d.txt"));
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

    app_set_active(false);
    app_set_active(true);
    fake_finish_work();
    CHECK(listed("12.txt").y == y);
    click_name("12.txt");
    CHECK(strcmp(current_path(), "/project/12.txt") == 0 && listed("12.txt").y == y && app.left.view.scroll_y == 0);
    app_command(COMMAND_ZOOM_IN);
    CHECK(is_listed("12.txt") && !is_listed("00.txt") && listed("11.txt").y < 3 * row);
    app_command(COMMAND_ZOOM_RESET);

    app_mouse_move(50, 300);
    app_scroll(0, 100000);
    CHECK(is_drawn("漢") && is_drawn("Æ") && !is_listed("12.txt") && item_of("漢", 0)->y + row <= 600);
    CHECK(is_above("99.txt", "Ærø.txt") && is_drawn("…") && !shows("wide"));
    app_scroll(0, -100000);
    CHECK(listed("01.txt").y - row > 0 && is_listed("00.txt"));

    app_scroll(0, 100000);

    for (int i = 0; i < 98; i++) {
        snprintf(path, sizeof path, "/project/%02d.txt", i);
        platform_delete(path);
    }

    app_set_active(true);
    fake_finish_work();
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

    drag(before - 2, before + 98);
    CHECK(app.left.x == before + 100 && app.left.view.width == 800 - app.left.x);
    CHECK(!shows("…") && shows("a name of quite some length.c"));
    click(30, 15);
    CHECK(tab_count() == 1 && app_cursor_box().x > app.left.x && app.left.x == before + 100);

    drag(app.left.x + 1, before + 51);
    CHECK(app.left.x == before + 50 && cursor_offset() == 0);
    Box cursor = app_cursor_box();
    app_mouse_down(cursor.x + 4.5f * 13 * 0.6f, cursor.y + 1, 2, false);
    app_mouse_up();
    app_command(COMMAND_COPY);
    CHECK(strcmp(fake.clipboard, "one") == 0 && !app_over_edge(cursor.x, 300));

    drag(app.left.x, -100);
    CHECK(app.left.x > 50);
    drag(app.left.x, 5000);
    CHECK(app.left.x > before && app.left.view.width >= 200);

    float wide = app.left.x;
    app_resize(360, 200, 2);
    CHECK(app.left.x < before && app.left.view.width >= 200);
    app_resize(800, 600, 2);
    CHECK(app.left.x == wide);

    app_open("/project");
    CHECK(app.left.x == wide);

    for (int width = 1; width < 200; width += 7) {
        app_resize((float)width, 100, 2);
        CHECK(app_draw()->count > 0 && app.left.view.width >= 1 && app.left.x <= (float)width);
    }

    stop();
}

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
    CHECK(shows("int three;") && strcmp(current_path(), "/project/b.h") == 0 && app_cursor_box().x > side);
    CHECK(is_highlighted("b.h") && !is_highlighted("a.c"));
    app_mouse_move(30, y);
    app_hold_command(true);
    CHECK(!app_over_link() && !say_result("textDocument/definition", "null"));
    app_hold_command(false);

    app_mouse_move(30, 300);
    app_scroll(0, 1000);
    CHECK(app.left.view.scroll_y == 0 && is_listed("a.c"));
    app_mouse_move(side + 100, 300);
    app_scroll(0, 20);
    CHECK(app.left.view.scroll_y > 0);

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
    CHECK(shows("Execute") && shows("settings: open") && shows("sidebar: new file"));
    CHECK(box.color == theme_for(false)->panel);
    CHECK(box.x + box.width / 2 == 400 && box.y > 0 && box.y < 100);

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

    app_command(COMMAND_SELECT_ALL);
    type("workspace: close");
    CHECK(app_key(KEY_ENTER, 0) && app_draw()->count == 0);
    app_command(COMMAND_PANEL);
    CHECK(app_key(KEY_ESCAPE, 0) && app_draw()->count == 0);
    CHECK(fake.start_shown && !fake.modified);
    stop();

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
    CHECK(app_close_panel() && app_input_context().length == 4 && !app_close_panel());
    app_command(COMMAND_PANEL);
    app_mouse_down(400, 550, 1, false);
    app_mouse_up();
    type("my ");
    CHECK(fake.modified && app_input_context().length == 7);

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

    app_command(COMMAND_PANEL);
    app_key(KEY_UP, 0);

    for (int i = 0; i < 20; i++) {
        app_key(KEY_DOWN, 0);
    }

    CHECK(app_key(KEY_ENTER, 0));
    CHECK(shows("new") && !shows("one") && !fake.modified && fake.questions == 0);

    fake_file("/a.txt", "newer");
    app_command(COMMAND_PANEL);
    type("workspace");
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

    type("my ");
    int answers[] = {CANCEL, DONT_SAVE};

    for (int i = 0; i < 2; i++) {
        app_command(COMMAND_PANEL);
        type("workspace: reload");
        fake_answer(answers[i]);
        app_key(KEY_ENTER, 0);
        CHECK(fake.modified == (i == 0) && shows("my newer") == (i == 0));
    }

    type("my ");
    platform_delete("/a.txt");
    app_command(COMMAND_PANEL);
    type("reload");
    app_key(KEY_ENTER, 0);
    CHECK(fake.modified && shows("my newer") && strstr(fake.last_question, "Couldn’t reload"));
    stop();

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

    app_resize(400, 120, 2);
    app_command(COMMAND_PANEL);
    CHECK(shows("git: compare to main") && !shows("git: show changes"));
    app_key(KEY_DOWN, 0);
    CHECK(!shows("git: compare to main") && shows("git: restore"));
    app_resize(400, 600, 2);
    CHECK(shows("git: show changes") && shows("theme: choose"));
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

    fake_file("/a.txt", "fresh");
    app_set_active(true);
    app_command(COMMAND_SELECT_ALL);
    app_command(COMMAND_COPY);
    CHECK(strcmp(fake.clipboard, "fresh") == 0);
    stop();
}

static size_t selected(void) {
    InputContext context = app_input_context();

    return context.selection_end - context.selection_start;
}

static size_t cursor_line(void) {
    return buffer_line_at(app.left.editor.buffer, app.left.editor.selections[0].head);
}

static void test_live_file(void) {
    enum { LINES = 200 };
    char text[LINES * 10] = "";
    char longer[LINES * 10 + 100];
    size_t length = 0;

    for (int i = 0; i < LINES; i++) {
        length += (size_t)snprintf(text + length, sizeof text - length, "line %d\n", i);
    }

    fake_file("/project/src/a.txt", text);
    fake_file("/project/src/b.txt", "b");
    start("/project");
    app_open("/project/src/a.txt");
    app_set_active(false);
    editor_select(&app.left.editor, buffer_line_start(app.left.editor.buffer, 100), buffer_line_start(app.left.editor.buffer, 100) + 4);
    app.left.view.scroll_y = 90 * (double)app.left.view.font.line_height;

    snprintf(longer, sizeof longer, "new\nnew\nnew\n%.*send\n", (int)length - 9, text);
    fake_file("/project/src/a.txt", longer);
    fake_change("/project/src");
    CHECK(cursor_line() == 103 && selected() == 4 && !fake.modified);
    CHECK(fabs(app.left.view.scroll_y - 93 * (double)app.left.view.font.line_height) < 1);

    app_command(COMMAND_UNDO);
    CHECK(fake.modified && buffer_length(app.left.editor.buffer) == length);
    fake_file("/project/src/a.txt", "other");
    fake_change("/project/src");
    CHECK(buffer_length(app.left.editor.buffer) == length && fake.modified);
    app_command(COMMAND_REDO);
    CHECK(!fake.modified);

    fake_change("/project/src");
    CHECK(buffer_length(app.left.editor.buffer) == 5 && cursor_offset() == 0 && app.left.view.scroll_y <= 0);

    uint64_t revision = app.left.editor.revision;
    fake_file("/project/src/a.txt", "other");
    fake_change("/project/src");
    CHECK(app.left.editor.revision == revision);
    app_compose("x", 1, 1);
    fake_file("/project/src/a.txt", "another");
    fake_change("/project/src");
    CHECK(app.left.editor.revision == revision);
    app_compose("", 0, 0);
    fake_change("/project/src");
    CHECK(shows("another"));

    app_open("/project/src/b.txt");
    fake_file("/project/src/a.txt", "latest");
    fake_change("/project/src");
    CHECK(shows("b") && !shows("latest"));
    app_open("/project/src/a.txt");
    CHECK(shows("latest"));

    platform_delete("/project/src/a.txt");
    fake_change("/project/src");
    CHECK(shows("latest"));
    fake_answer(DONT_SAVE);
    stop();
}

static bool text_begins(const char *start) {
    char text[256];
    size_t length = strlen(start);
    CHECK(length <= sizeof text);

    return buffer_read(app.left.editor.buffer, 0, length, text) == length && memcmp(text, start, length) == 0;
}

static bool has_text(const char *text) {
    return buffer_length(app.left.editor.buffer) == strlen(text) && text_begins(text);
}

static void add_indented_line(void) {
    app_command(COMMAND_DOCUMENT_END);
    app_command(COMMAND_NEWLINE);
    app_command(COMMAND_TAB);
}

// `line` is the line ending and the indentation of a line that is added at the end.
static bool adds(const char *text, const char *line) {
    char wanted[64];
    snprintf(wanted, sizeof wanted, "%s%s", text, line);
    add_indented_line();
    bool added = has_text(wanted);
    app_command(COMMAND_UNDO);
    app_command(COMMAND_UNDO);

    return added && has_text(text);
}

static void test_style_of_newer_text(void) {
    static const struct {
        const char *before;
        const char *line_before;
        const char *after;
        const char *line_after;
    } cases[] = {
        {"", "\n    ", "all:\n\tcc\n", "\n\t"},
        {"a\n\tb\n", "\n\t", "a\n  b\n", "\n  "},
        {"a\r\nb\r\n", "\r\n    ", "a\nb\n", "\n    "},
        {"a\nb\n", "\n    ", "a\r\nb\r\n", "\r\n    "},
        // Without anything to go by, it is as if the file had just been opened.
        {"a\r\n\tb\r\n", "\r\n\t", "", "\n    "},
        {"a\r\n  b\r\n", "\r\n  ", "a", "\n    "},
    };

    for (size_t i = 0; i < sizeof cases / sizeof *cases * 2; i++) {
        const char *before = cases[i / 2].before;
        const char *after = cases[i / 2].after;
        fake_file("/a.txt", before);
        start("/a.txt");
        fake_file("/a.txt", after);

        if (i % 2 == 0) {
            app_set_active(true);
        } else {
            run_action("workspace: reload");
        }

        CHECK(has_text(after) && !fake.modified);

        if (!adds(after, cases[i / 2].line_after)) {
            fprintf(stderr, "case %zu\n", i / 2);
            CHECK(false);
        }

        app_command(COMMAND_UNDO);
        CHECK(has_text(before));
        app_command(COMMAND_REDO);
        CHECK(has_text(after) && adds(after, cases[i / 2].line_after));
        app_command(COMMAND_UNDO);
        CHECK(adds(before, cases[i / 2].line_before));
        fake_answer(DONT_SAVE);
        stop();
    }

    fake_file("/a.txt", "");
    start("/a.txt");
    platform_copy("a\n\tb\n", 5);
    app_command(COMMAND_PASTE);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    run_action("workspace: reload");
    CHECK(adds("a\n\tb\n", "\n\t"));
    fake_answer(DONT_SAVE);
    stop();
}

static void click_bar(size_t line) {
    app_mouse_down(app.left.x + 2, app.left.y + view_line_top(&app.left.view, line) + 2, 1, false);
    app_mouse_up();
}

static size_t old_rows(void) {
    app_draw();

    return app.left.view.gap_rows;
}

static void test_old_lines(void) {
    fake_file("/project/a.txt", "one\ntwo\nthree\nfour\nnew\n");
    fake_file("/project/b.txt", "b\n");
    fake.committed = "one\nTWO\nAND\nthree\ngone\nfour\n";
    start("/project");
    click_name("a.txt");
    app_draw();
    fake_finish_work();
    const Theme *theme = theme_for(false);
    float line_height = app.left.view.font.line_height;

    float below = view_line_top(&app.left.view, 2);
    click_bar(1);
    CHECK(old_rows() == 2 && cursor_line() == 1 && shows("TWO") && shows("AND") && !fake.modified);
    CHECK(view_line_top(&app.left.view, 2) == below + 2 * line_height && bar_at(1) == theme->changed);
    CHECK(!app_over_text(app.left.x + 2, app.left.y + view_line_top(&app.left.view, 1) + 2));
    app_mouse_move(app.left.x + 2, app.left.y + view_line_top(&app.left.view, 1) + 2);
    CHECK(app_over_link());
    CHECK(!app_over_edge(app.left.x + 2, app.left.y + view_line_top(&app.left.view, 1) + 2));
    CHECK(app_over_edge(app.left.x + 2, app.left.y + view_line_top(&app.left.view, 0) + 2));
    app_mouse_move(app.left.x + 100, app.left.y + 2);
    CHECK(!app_over_link());

    float text = app.left.x + view_text_left(&app.left.view, &app.left.editor) + 1;
    app_mouse_down(text, app.left.y + view_line_top(&app.left.view, 3) + 2, 1, false);
    app_mouse_up();
    CHECK(cursor_line() == 3);
    app_mouse_down(text, app.left.y + view_line_top(&app.left.view, 1) - line_height, 1, false);
    app_mouse_up();
    CHECK(cursor_line() == 1);

    app_command(COMMAND_DOCUMENT_START);
    type("x\ny\n");
    app_draw();
    fake_finish_work();
    CHECK(old_rows() == 2 && app.left.view.gap_line == 3);
    app_command(COMMAND_UNDO);
    app_draw();
    fake_finish_work();
    CHECK(old_rows() == 2 && app.left.view.gap_line == 1);

    click_bar(1);
    CHECK(old_rows() == 0 && !shows("TWO"));
    click_bar(1);
    click_bar(3);
    CHECK(old_rows() == 1 && shows("gone") && !shows("TWO") && bar_at(3) == 0);
    click_bar(3);
    CHECK(old_rows() == 1);
    click_bar(4);
    CHECK(old_rows() == 0 && !shows("gone") && cursor_line() == 4);

    click_bar(1);
    app_set_active(false);
    CHECK(old_rows() == 2);
    fake_change("/project");
    app_set_active(true);
    CHECK(old_rows() == 2);

    while (fake_finish_one()) {
        CHECK(old_rows() == 2 && bar_at(1) == theme->changed);
    }

    click_bar(1);
    CHECK(old_rows() == 0);

    click_bar(1);
    click_name("b.txt");
    CHECK(old_rows() == 0 && !shows("TWO"));
    fake_finish_work();
    CHECK(old_rows() == 0);
    click_bar(0);
    CHECK(old_rows() == 6);
    fake_file("/project/a.txt", "zero\none\ntwo\nthree\nfour\nnew\n");
    app_open("/project/a.txt");
    CHECK(old_rows() == 2);

    while (fake_finish_one()) {
        CHECK(old_rows() == 2 && shows("TWO"));
    }

    CHECK(app.left.view.gap_line == 2 && bar_at(2) == theme->changed);
    app_open("/project/b.txt");
    CHECK(old_rows() == 6);
    fake_finish_work();
    CHECK(old_rows() == 6 && app_close_tab());

    CHECK(strcmp(current_path(), "/project/a.txt") == 0 && old_rows() == 2 && app_close_tab());
    fake_file("/project/a.txt", "one\ntwo\nthree\nfour\nnew\n");
    app_open("/project/a.txt");
    CHECK(old_rows() == 0);
    fake_finish_work();
    CHECK(old_rows() == 0 && !shows("TWO"));

    click_bar(1);
    run_action("git: restore");
    CHECK(has_text("one\nTWO\nAND\nthree\nfour\nnew\n") && fake.modified && old_rows() == 0 && cursor_line() == 1);
    app_command(COMMAND_UNDO);
    CHECK(has_text("one\ntwo\nthree\nfour\nnew\n") && !fake.modified);

    app_draw();
    fake_finish_work();
    CHECK(!shows("Restore"));
    click_bar(1);
    CHECK(shows("Restore"));
    app_command(COMMAND_DOCUMENT_END);
    type("z");
    app_command(COMMAND_UNDO);
    Box button = restore_button(&app.left.view, &(LineChange){1, 1, 1, 2});
    float x = app.left.x + button.x + 5;
    float y = app.left.y + button.y + 5;
    app_mouse_move(x, y);
    CHECK(app_over_link() && !app_over_text(x, y));
    app_mouse_down(x, y, 1, false);
    app_mouse_up();
    CHECK(has_text("one\nTWO\nAND\nthree\nfour\nnew\n") && !shows("Restore") && old_rows() == 0);
    CHECK(cursor_line() == 1 && !app_over_link());
    app_command(COMMAND_UNDO);
    CHECK(has_text("one\ntwo\nthree\nfour\nnew\n") && !fake.modified);

    app_command(COMMAND_SELECT_ALL);
    run_action("git: restore");
    CHECK(has_text(fake.committed));
    fake_finish_work();
    app_draw();
    run_action("git: restore");
    CHECK(has_text(fake.committed));
    app_command(COMMAND_UNDO);
    CHECK(has_text("one\ntwo\nthree\nfour\nnew\n"));

    app_draw();
    fake_finish_work();
    click_bar(1);
    CHECK(old_rows() == 2);
    fake.committed = "one\ntwo\nthree\nfour\nnew\n";
    fake_change("/project/.git");
    fake_wait(5);
    CHECK(old_rows() == 0);
    stop();
}

static void test_restoring_ends(void) {
    static const struct {
        const char *committed;
        const char *now;
        const char *converted; // What it is if Git converts the endings, or NULL if that makes no difference.
    } texts[] = {
        {"a", "a\nb", NULL},
        {"a", "a\nb\n", NULL},
        {"a\n", "a\nb", NULL},
        {"a\nb", "a", NULL},
        {"a\nb\n", "a", NULL},
        {"a\nb", "a\n", NULL},
        {"", "a\n", NULL},
        {"a\n", "", NULL},
        {"a\nb\nc", "a\nc", NULL},
        {"a\nb", "c\n", NULL},
        {"a", "a\n", NULL},
        {"a\n", "a", NULL},
        {"a\n\n", "a", NULL},
        {"a\r\nb\r\n", "a\r\nc\r\n", NULL},
        {"a\r\nb\r\nc\nd\r\ne\r\n", "a\r\nb\r\nC\nd\r\ne\r\n", "a\r\nb\r\nc\r\nd\r\ne\r\n"},
        {"a\nb\r\nc\nd\n", "a\nc\nd\n", NULL},
        {"a\nb\nc\r\nd\r\n", "a\nb\n", NULL},
        {"a\nb\r\nc", "a\nb", NULL},
        {"a\r\nb\n", "x\ny\n", NULL},
        {"a\r\nb\r\n", "a\r", NULL},
        {"a\nb\n", "a\r\nb\r\n", "a\r\nb\r\n"},
        {"a\r\nb\r\n", "a\nb\n", NULL},
        {"a\nb\nc\n", "a\r\nB\r\nc\r\n", "a\r\nb\r\nc\r\n"},
        {"a\nb\nc\n", "a\r\nb", "a\r\nb\r\nc\r\n"},
        {"a\nb\nc", "a\r\nb\r\nd\r\n", "a\r\nb\r\nc"},
        {"a\nb\n", "x\r\ny\r\n", "a\r\nb\r\n"},
        {"a\r\nb\nc\r\n", "a\nb\nc\n", NULL},
    };
    enum { TEXTS = sizeof texts / sizeof *texts };

    for (size_t i = 0; i < 2 * TEXTS; i++) {
        bool converted = i >= TEXTS;
        const char *committed = texts[i % TEXTS].committed;
        const char *expected = converted && texts[i % TEXTS].converted ? texts[i % TEXTS].converted : committed;
        fake.committed = committed;
        fake.endings_converted = converted;
        fake_file("/project/a.txt", texts[i % TEXTS].now);
        start("/project/a.txt");
        app_draw();
        fake_finish_work();
        app_command(COMMAND_SELECT_ALL);
        run_action("git: restore");

        if (!has_text(expected)) {
            fprintf(stderr, "case %zu\n", i);
            CHECK(false);
        }

        fake_answer(DONT_SAVE);
        stop();
    }
}

// Only the last carriage return belongs to the end of a line. The editor shows the others, so the list has to as well.
static void check_returns(bool converted) {
    fake.endings_converted = converted;
    fake.committed = converted ? "one\ntwo\n" : "one\r\ntwo\r\n";
    fake.compared = ":100644 100644 aa 00 M\na.txt\n";
    fake_file("/project/a.txt", "one\r\r\ntwo\r\n\r\r\nlast\r");
    start("/project/a.txt");
    run_action("git: show changes");
    fake_finish_work();
    CHECK(shows("one␍") && shows("last␍"));
    CHECK(has_text("a.txt\none\none\r\r\ntwo\n\r\r\nlast\r"));
    CHECK(state_of(1) == LINE_REMOVED && state_of(2) == LINE_ADDED && state_of(3) == LINE_SAME);
    CHECK(state_of(4) == LINE_ADDED && state_of(5) == LINE_ADDED);
    stop();
}

static void test_line_endings(void) {
    const Theme *theme = theme_for(false);
    fake_file("/project/a.txt", "one\ntwo\r\nthree\nfour");
    fake.committed = "one\ntwo\nthree\nfour\n";
    fake.compared = ":100644 100644 aa 00 M\na.txt\n";
    start("/project/a.txt");
    app_draw();
    fake_finish_work();

    CHECK(bar_at(0) == 0 && bar_at(1) == theme->changed && bar_at(2) == 0 && bar_at(3) == theme->changed);
    click_bar(1);
    CHECK(old_rows() == 1);
    run_action("git: show changes");
    fake_finish_work();
    CHECK(has_text("a.txt\none\ntwo\ntwo\nthree\nfour\nfour"));
    CHECK(state_of(1) == LINE_SAME && state_of(2) == LINE_REMOVED && state_of(3) == LINE_ADDED);
    CHECK(state_of(4) == LINE_SAME && state_of(5) == LINE_REMOVED && state_of(6) == LINE_ADDED);
    CHECK(app_close_tab());

    app_command(COMMAND_DOCUMENT_END);
    app_command(COMMAND_NEWLINE);
    app_draw();
    fake_finish_work();
    CHECK(bar_at(1) == theme->changed && bar_at(3) == 0);

    click_bar(1);
    click_bar(1);
    Box button = restore_button(&app.left.view, &(LineChange){1, 1, 1, 1});
    app_mouse_down(app.left.x + button.x + 5, app.left.y + button.y + 5, 1, false);
    app_mouse_up();
    CHECK(has_text(fake.committed));
    fake_answer(DONT_SAVE);
    stop();

    fake.committed = "one\ntwo\nthree\n";
    fake.compared = ":100644 100644 aa 00 M\na.txt\n";
    fake.endings_converted = true;
    fake_file("/project/a.txt", "one\r\nTWO\r\nthree\r\n");
    start("/project/a.txt");
    app_draw();
    fake_finish_work();
    CHECK(bar_at(0) == 0 && bar_at(1) == theme->changed && bar_at(2) == 0);
    run_action("git: show changes");
    fake_finish_work();
    CHECK(has_text("a.txt\none\ntwo\nTWO\nthree"));
    stop();
    check_returns(true);
    check_returns(false);

    fake.committed = NULL;
    static const char *const edits[][2] = {
        {"one\ntwo\nlast", "one\ntwo\nnew\nmore\nlast\n"},
        {"one\ntwo\nlast\n", "one\ntwo\nnew\nmore\nlast"},
        {"one\ntwo\nlast\n", "one\r\ntwo\r\nnew\r\nmore\r\nlast\r\n"},
        {"one\ntwo\nlast", "one\r\nTWO\r\nnew\r\nmore\r\nlast\r\n"},
    };

    for (size_t i = 0; i < sizeof edits / sizeof *edits; i++) {
        fake_file("/project/a.txt", edits[i][0]);
        start("/project/a.txt");
        app_command(COMMAND_DOWN);
        app_command(COMMAND_DOWN);
        app_command(COMMAND_RIGHT);
        fake_file("/project/a.txt", edits[i][1]);
        app_set_active(true);
        const Editor *editor = &app.left.editor;
        size_t head = editor->selections[0].head;
        CHECK(has_text(edits[i][1]) && cursor_line() == 4 && head == buffer_line_start(editor->buffer, 4) + 1);
        stop();
    }
}

static LineState state_of(size_t line) {
    DrawOptions options = {0};
    prepare_listing(&options);

    return options.lines[line].state;
}

static void test_changes(void) {
    fake_file("/project/src/a.txt", "1\n2\n3\n4\n5\n6\nnew\n8\n9\n10\n11\n12\n13\n14\n15\n");
    fake_file("/project/new.txt", "fresh\n");
    fake.committed = "1\n2\n3\n4\n5\n6\n7\nseven\n8\n9\n10\n11\n12\n13\n14\n";
    fake.compared = ":100644 100644 aa 00 M\nsrc/a.txt\n:100644 000000 aa 00 D\nsrc/gone.txt\n";
    fake.fresh = "new.txt\n";
    start("/project");
    run_action("git: show changes");
    fake_finish_work();
    CHECK(current_listing() && strcmp(display_name(current_tab()), "Changes") == 0 && !is_modified(current_tab()));
    CHECK(text_begins("new.txt\nfresh\n\nsrc/a.txt\n4\n5\n6\n7\nseven\nnew\n8\n9\n10\n\n12\n13\n14\n15\n\n"
                      "src/gone.txt\n1\n2\n"));
    CHECK(state_of(0) == LINE_ADDED && state_of(1) == LINE_ADDED && state_of(3) == LINE_CHANGED);
    CHECK(state_of(6) == LINE_SAME && state_of(7) == LINE_REMOVED && state_of(8) == LINE_REMOVED);
    CHECK(state_of(9) == LINE_ADDED && state_of(10) == LINE_SAME && state_of(17) == LINE_ADDED);
    CHECK(state_of(19) == LINE_REMOVED && state_of(20) == LINE_REMOVED);

    CHECK(cursor_line() == 1);
    app_command(COMMAND_DOWN);
    CHECK(cursor_line() == 7);
    app_key(KEY_ENTER, 0);
    CHECK(strcmp(current_path(), "/project/src/a.txt") == 0 && cursor_line() == 6);
    size_t tabs = tab_count();
    app_key('-', MODIFIER_CONTROL);
    fake_wait(5);
    CHECK(current_listing() && cursor_line() == 7);
    app_command(COMMAND_DOWN);
    app_command(COMMAND_DOWN);
    CHECK(cursor_line() == 20 && app_key(KEY_ENTER, 0) && current_listing() && tab_count() == tabs);
    app_command(COMMAND_UP);
    CHECK(cursor_line() == 17);

    fake_file("/project/new.txt", "fresh\nmore\n");
    fake_change("/project");
    fake_wait(5);
    CHECK(text_begins("new.txt\nfresh\nmore\n\nsrc") && cursor_line() == 18);
    uint64_t revision = app.left.editor.revision;
    fake_change("/project");
    fake_wait(5);
    CHECK(app.left.editor.revision == revision && cursor_line() == 18);

    app_open("/project/new.txt");
    app_command(COMMAND_DOCUMENT_START);
    type("typed ");
    run_action("git: show changes");
    fake_finish_work();
    CHECK(text_begins("new.txt\ntyped fresh\nmore\n") && tab_count() == tabs + 1);

    run_action("git: compare to main");
    fake_wait(5);
    CHECK(strcmp(display_name(current_tab()), "Changes since origin/main") == 0 && tab_count() == tabs + 2);
    app_draw();
    fake_wait(5);
    CHECK(strcmp(display_name(current_tab()), "Changes since origin/main") == 0);
    CHECK(app_close_tab());

    fake_file_bytes("/project/new.bin", "a\0b", 3);
    fake.compared = "";
    fake.fresh = "new.bin\n";
    run_action("git: show changes");
    fake_wait(5);
    CHECK(shows("new.bin") && buffer_length(app.left.editor.buffer) == 7);
    fake.fresh = "";
    fake_change("/project");
    fake_wait(5);
    CHECK(current_listing() && buffer_length(app.left.editor.buffer) == 0);
    app_command(COMMAND_DOWN);
    CHECK(app_key(KEY_ENTER, 0) && current_listing());

    fake.main_missing = true;
    int questions = fake.questions;
    fake_answer(0);
    run_action("git: compare to main");
    fake_finish_work();
    CHECK(fake.questions == questions + 1 && strstr(fake.last_question, "main branch"));

    // Git needs a copy of its index, which a full disk has no place for.
    fake_file("/project/.git/index", "");
    fake.changes_fail = true;
    run_action("git: show changes");
    fake_finish_work();
    CHECK(fake.questions == questions + 2 && strstr(fake.last_detail, "temporary copy"));
    fake.changes_fail = false;

    run_action("git: show changes");
    fake_answer(DONT_SAVE);
    run_action("workspace: close");
    fake_finish_work();
    CHECK(tab_count() == 0);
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

static void undo_and_wait(void) {
    app_command(COMMAND_UNDO);
    CHECK(text_is("a") && !fake.modified);
    CHECK(strstr(fake_contents("/recovery/2"), "my a") && strcmp(fake_contents("/a.txt"), "a") == 0);
}

static void type_and_wait(void) {
    type("2");
    CHECK(strstr(fake_contents("/recovery/2"), "1my a"));
}

static void test_saving_shared(void) {
    fake_file("/a.txt", "a");
    fake.shared = "/a.txt";
    start("/a.txt");

    type("my ");
    fake_wait(1.1);
    CHECK(fake_contents("/recovery/1") && !fake_contents("/recovery/2"));
    app_command(COMMAND_SAVE);
    fake.before_shared = undo_and_wait;
    CHECK(fake_finish_one() && !fake.before_shared && fake.shared_writes == 1);
    CHECK(strcmp(fake_contents("/a.txt"), "my a") == 0 && !fake_contents("/recovery/2"));
    CHECK(fake.modified && text_is("a"));
    fake_wait(1.1);
    CHECK(strstr(fake_contents("/recovery/1"), "/a.txta"));
    app_command(COMMAND_REDO);
    CHECK(!fake.modified);
    fake_finish_work();
    CHECK(!fake_contents("/recovery/1"));

    app_command(COMMAND_DOCUMENT_START);
    type("1");
    app_command(COMMAND_SAVE);
    fake.before_shared = type_and_wait;
    fake_wait(5);
    CHECK(!fake.before_shared && strcmp(fake_contents("/a.txt"), "1my a") == 0 && fake.modified);
    CHECK(strstr(fake_contents("/recovery/1"), "12my a") && !fake_contents("/recovery/2"));
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake_contents("/a.txt"), "12my a") == 0 && !fake.modified && fake.shared_writes == 3);
    CHECK(!fake_contents("/recovery/1") && !fake_contents("/recovery/2"));
    stop();
}

static void test_failing_shared(void) {
    fake_file("/a.txt", "a");
    fake.shared = "/a.txt";
    start("/a.txt");

    // Nothing was written yet, so the text from before is still the one that the file has.
    fake.writes_fail = true;
    type("my ");
    fake_wait(1.1);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(fake.questions == 1 && strcmp(fake.last_detail, "The disk is full.") == 0 && !fake_contents("/recovery/2"));
    app_command(COMMAND_UNDO);
    CHECK(!fake.modified);
    app_command(COMMAND_REDO);
    fake.writes_fail = false;

    // After half of it was written, that text is gone too. The copy is the recovery file from then on.
    fake.shared_fails = true;
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(fake.questions == 2 && strstr(fake.last_question, "Couldn’t save “a.txt”"));
    CHECK(strstr(fake.last_detail, "The disk is full. Only a part of the file was written."));
    CHECK(strcmp(fake_contents("/a.txt"), "my") == 0);
    CHECK(!fake_contents("/recovery/1") && strstr(fake_contents("/recovery/2"), "my a"));
    app_command(COMMAND_UNDO);
    app_set_active(true);
    CHECK(fake.modified && text_is("a"));
    fake_wait(5);
    CHECK(!strstr(fake_contents("/recovery/2"), "my a") && fake.modified);

    // Closing says so, and another failure before anything is written changes nothing about that.
    fake.writes_fail = true;
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(fake.questions == 3 && fake_contents("/recovery/2") && !fake_contents("/recovery/1"));
    fake_answer(CANCEL);
    CHECK(app_close_tab() && tab_count() == 1 && strstr(fake.last_detail, "the text from before is gone too"));
    fake.writes_fail = false;
    fake.shared_fails = false;
    fake_answer(SAVE);
    CHECK(app_close_tab() && tab_count() == 1);
    fake_finish_work();
    CHECK(tab_count() == 0 && strcmp(fake_contents("/a.txt"), "a") == 0);
    CHECK(!fake_contents("/recovery/1") && !fake_contents("/recovery/2"));

    // Without a safe copy the file is replaced as a whole.
    int writes = fake.shared_writes;
    app_open("/a.txt");
    fake.copies_fail = true;
    type("5");
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(strcmp(fake_contents("/a.txt"), "5a") == 0 && fake.shared_writes == writes && !fake.modified);
    stop();
}

static int recovery_flags(const char *path) {
    int flags = -1;
    sscanf(fake_contents(path), "swan-recovery 1 %*d %*d %*d %d", &flags);

    return flags;
}

static void test_failing_shared_while_recovering(void) {
    fake_file_bytes("/a.txt", "\xEF\xBB\xBF" "a", 4);
    fake_file("/b.txt", "b");
    fake.shared = "/a.txt";
    start("/a.txt");
    fake.busy = true;
    type("my ");
    fake_wait(1.1);
    app_command(COMMAND_SAVE);

    // An older text was still being written to the recovery file, and that never comes back.
    fake.busy = false;
    fake.shared_fails = true;
    fake_finish_work();
    CHECK(!fake_contents("/recovery/1") && strstr(fake_contents("/recovery/2"), "my a"));
    type("new ");
    fake_wait(5);
    CHECK(!fake_contents("/recovery/1") && strstr(fake_contents("/recovery/2"), "my new a"));

    // Nor does a newer text that was still being written, so it is written again.
    fake.busy = true;
    app_command(COMMAND_SAVE);
    type("er ");
    fake_wait(1.1);
    fake.busy = false;
    fake_finish_work();
    CHECK(!fake_contents("/recovery/2") && strstr(fake_contents("/recovery/1"), "my new a"));
    fake_wait(5);
    CHECK(!fake_contents("/recovery/2") && strstr(fake_contents("/recovery/1"), "my new er a"));

    // A recovery file from before the save that worked says nothing about damage any more.
    CHECK(recovery_flags("/recovery/1") == 3);
    fake.shared_fails = false;
    fake.busy = true;
    app_command(COMMAND_SAVE);
    type("and ");
    fake_wait(1.1);
    fake.busy = false;
    fake_wait(5);
    CHECK(recovery_flags("/recovery/1") == 1);

    fake.shared_fails = true;
    app_command(COMMAND_SAVE);
    fake_finish_work();
    type("so ");
    fake_wait(5);

    // After a crash, there is one text for the file, which is the newest, and Swan still says that the file is damaged.
    char recovered[256];
    snprintf(recovered, sizeof recovered, "%s", fake_contents(fake_contents("/recovery/1") ? "/recovery/1" : "/recovery/2"));
    stop();
    fake_file("/orphan/1", recovered);
    fake.orphans[0] = "/orphan/1";
    fake_answer(0);
    start(NULL);
    CHECK(tab_count() == 1 && text_is("my new er and so a") && strstr(fake.last_detail, "only a part of the text"));
    fake_answer(CANCEL);
    CHECK(app_close_tab() && tab_count() == 1 && strstr(fake.last_detail, "the text from before is gone too"));
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(!fake.modified && strcmp(fake_contents("/a.txt"), "\xEF\xBB\xBFmy new er and so a") == 0 && !fake_contents("/orphan/1"));
    type("5");
    fake_answer(CANCEL);
    CHECK(app_close_tab() && tab_count() == 1 && strstr(fake.last_detail, "Your changes will be lost"));
    stop();
}

static void test_reloading_half_written(void) {
    fake_file("/a.txt", "abcd");
    fake.shared = "/a.txt";
    fake.shared_fails = true;
    start("/a.txt");
    type("1");
    app_command(COMMAND_SAVE);
    fake_finish_work();
    fake_answer(DONT_SAVE);
    run_action("workspace: reload");
    CHECK(text_is("1a") && !fake.modified && !fake_contents("/recovery/1") && !fake_contents("/recovery/2"));
    type("2");
    fake_answer(CANCEL);
    CHECK(app_close_tab() && tab_count() == 1 && strstr(fake.last_detail, "Your changes will be lost"));
    stop();
}

static void test_failing_save_as(void) {
    fake_file("/a.txt", "a");
    fake_file("/b.txt", "b");
    start("/a.txt");
    fake.writes_fail = true;
    fake_choose("/b.txt");
    app_command(COMMAND_SAVE_AS);
    fake_finish_work();
    CHECK(strstr(fake.last_question, "Couldn’t save “b.txt”") && fake.modified && text_is("a"));
    fake_wait(5);
    CHECK(strstr(fake_contents("/recovery/1"), "/b.txta"));
    fake_answer(CANCEL);
    CHECK(app_close_tab() && tab_count() == 1);

    type("my ");
    app_command(COMMAND_UNDO);
    CHECK(text_is("a") && fake.modified);
    fake.writes_fail = false;
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(!fake.modified && strcmp(fake_contents("/b.txt"), "a") == 0 && !fake_contents("/recovery/1"));
    stop();
}

static void test_recovery_after_save_as(void) {
    fake_file("/a.txt", "a");
    fake_file("/b.txt", "b");
    fake.shared = "/b.txt";
    start("/a.txt");
    type("my ");
    fake_wait(1.1);
    CHECK(strstr(fake_contents("/recovery/1"), "/a.txt"));

    // The recovery file is about the new file, also if nothing could be written.
    fake_choose("/b.txt");
    fake.writes_fail = true;
    app_command(COMMAND_SAVE_AS);
    fake_wait(5);
    CHECK(strstr(fake_contents("/recovery/1"), "/b.txtmy a") && strcmp(fake_contents("/a.txt"), "a") == 0);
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

    fake_answer(DONT_SAVE);
    app_close_tab();
    CHECK(!fake_contents("/recovery/2") && fake_contents("/recovery/1"));
    app_command(COMMAND_NEW);
    type("scrap");
    fake_wait(1.1);
    CHECK(strstr(fake_contents("/recovery/2"), "scrap") && fake.recoveries == 2);

    app_stop();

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

static const struct {
    const char *bytes;
    size_t width; // 0 for a tab.
    char letter;  // The same in both cases, and for signs that count as the same letter.
} symbols[] = {{"a", 1, 'a'},  {"A", 1, 'a'},  {"b", 1, 'b'},           {"k", 1, 'k'},
               {"\t", 0, '\t'}, {"中", 2, 'z'}, {"\xE2\x84\xAA", 1, 'k'}};

static size_t write_symbols(const unsigned char *text, size_t length, char *out) {
    size_t size = 0;

    for (size_t i = 0; i < length; i++) {
        size_t added = strlen(symbols[text[i]].bytes);
        memcpy(out + size, symbols[text[i]].bytes, added);
        size += added;
    }

    return size;
}

static void match_columns(const unsigned char *text, size_t length, const unsigned char *query, size_t query_length,
                          bool *columns) {
    size_t tab_width = (size_t)app.left.editor.tab_width;
    size_t column = 0;
    size_t match_end = 0;

    for (size_t i = 0; i < length; i++) {
        size_t same = 0;

        while (same < query_length && i + same < length &&
               symbols[text[i + same]].letter == symbols[query[same]].letter) {
            same++;
        }

        match_end = same == query_length ? i + query_length : match_end;
        size_t width = symbols[text[i]].width;
        width = width > 0 ? width : tab_width - column % tab_width;
        memset(columns + column, i < match_end, width);
        column += width;
    }
}

static void check_matches(const Frame *frame, size_t line, const bool *columns, size_t count) {
    const View *view = &app.left.view;
    double cell = (double)view->font.cell_width;
    double left = (double)(app.left.x + view_text_left(view, &app.left.editor)) - view->scroll_x;
    double right = (double)(app.left.x + view->width);
    float y = app.left.y + view_line_top(view, line);

    // Only the middle of each column, because the first and last ones can be cut off.
    for (size_t i = (size_t)ceil(view->scroll_x / cell); i < count && left + ((double)i + 0.5) * cell < right; i++) {
        float x = (float)(left + ((double)i + 0.5) * cell);
        bool drawn = false;

        for (size_t j = 0; j < frame->count && !drawn; j++) {
            const DrawItem *item = &frame->items[j];
            drawn = item->text_length == 0 && item->color == theme_for(false)->search_result && item->y == y && x > item->x &&
                    x < item->x + item->width;
        }

        CHECK(drawn == columns[i]);
    }
}

static void fuzz_matches(uint64_t seed) {
    enum { LINES = 4, LONGEST = 40000, LONG_LINE = 1, LONGEST_QUERY = 300, WIDEST = LONGEST * 8 };
    static const size_t lengths[LINES] = {30, LONGEST, 200, 3000};
    // The last one is wider than the window.
    static const size_t query_lengths[] = {1, 2, 3, LONGEST_QUERY};
    static unsigned char text[LINES][LONGEST];
    static bool columns[LINES][WIDEST];
    static char bytes[LINES * (LONGEST * 3 + 1)];
    uint64_t state = seed * 2654435761u + 88172645463325252ull;
    size_t size = 0;
    // With few of them, nearly all matches overlap.
    size_t variety = 1 + random_number(&state) % (sizeof symbols / sizeof *symbols);

    for (size_t line = 0; line < LINES; line++) {
        for (size_t i = 0; i < lengths[line]; i++) {
            text[line][i] = (unsigned char)(random_number(&state) % variety);
        }

        size += write_symbols(text[line], lengths[line], bytes + size);
        bytes[size++] = '\n';
    }

    fake_file_bytes("/a.txt", bytes, size);
    start("/a.txt");
    CHECK(app.left.editor.tab_width <= 8);

    for (size_t i = 0; i < sizeof query_lengths / sizeof *query_lengths; i++) {
        const unsigned char *query = text[LONG_LINE] + random_number(&state) % (LONGEST - LONGEST_QUERY);
        char typed[LONGEST_QUERY * 3];
        app_command(COMMAND_FIND);
        app_command(COMMAND_SELECT_ALL);
        app_text(typed, write_symbols(query, query_lengths[i], typed), NO_REPLACEMENT, NO_REPLACEMENT);
        memset(columns, 0, sizeof columns);

        for (size_t line = 0; line < LINES; line++) {
            match_columns(text[line], lengths[line], query, query_lengths[i], columns[line]);
        }

        for (int step = 0; step < 30; step++) {
            const Frame *frame = app_draw();

            for (size_t line = 0; line < LINES; line++) {
                check_matches(frame, line, columns[line], WIDEST);
            }

            // First around the match that it went to, then far away.
            float range = step < 15 ? 1000 : 400000;
            app_scroll(range * ((float)(random_number(&state) % 1000) / 500 - 1), 0);
        }
    }

    stop();
}

static void test_hidden_characters(void) {
    fake_file("/ \xCC\x81.txt", "a \xCC\x82" "b\x7F\x01");
    start("/ \xCC\x81.txt");
    CHECK(is_drawn(" \xCC\x81") && is_drawn(" \xCC\x82") && !is_drawn(" "));
    CHECK(is_drawn("␡") && is_drawn("␁") && !is_drawn("\x7F"));
    stop();
}

static bool draws(const char *text, const char *sign) {
    fake_file("/signs.txt", text);
    start("/signs.txt");
    bool drawn = is_drawn(sign);
    stop();

    return drawn;
}

static void test_invisible_characters(void) {
    static const char *const newlines[] = {"\xC2\x85", "\xE2\x80\xA8", "\xE2\x80\xA9"};
    static const char *const others[] = {"\xC2\x80", "\xC2\x9F", "\xC2\xAD", "\xE2\x80\x8B", "\xE2\x80\xAE",
                                         "\xE2\x81\xA0", "\xEF\xBB\xBF", "\xF3\xA0\x80\x81", "\xE3\x85\xA4",
                                         "\xEF\xBF\xBC"};
    char text[16];

    for (size_t i = 0; i < sizeof newlines / sizeof *newlines; i++) {
        snprintf(text, sizeof text, "a%sb", newlines[i]);
        CHECK(draws(text, "␤") && !draws(text, newlines[i]));
    }

    for (size_t i = 0; i < sizeof others / sizeof *others; i++) {
        snprintf(text, sizeof text, "a%sb", others[i]);
        CHECK(draws(text, "⬚") && !draws(text, others[i]));
    }

    static const char *const groups[] = {"\xE2\x80\x8D", "\t\xE2\x80\x8C\xE2\x80\x8C", "\xEF\xBF\xBC\xEF\xB8\x8F",
                                         "\t\xF3\xA0\x81\x81\xF3\xA0\x81\x82", "\xE1\x85\x9F\xE1\x85\xA0"};

    for (size_t i = 0; i < sizeof groups / sizeof *groups; i++) {
        CHECK(draws(groups[i], "⬚"));
    }

    static const char *const ordinary[] = {
        "👨\xE2\x80\x8D👩\xE2\x80\x8D👧",
        "ی\xE2\x80\x8C",
        "क\xE0\xA5\x8D\xE2\x80\x8Dष",
        "🏴\xF3\xA0\x81\xA7\xF3\xA0\x81\xBF",
        "\xE1\x84\x80\xE1\x85\xA0\xE1\x86\xA8",
        "\xE1\xA0\x8E",
        "\xC2\xA0",
        "\xE3\x80\x80",
    };

    for (size_t i = 0; i < sizeof ordinary / sizeof *ordinary; i++) {
        CHECK(draws(ordinary[i], ordinary[i]) && !draws(ordinary[i], "⬚"));
    }
}

static void test_stray_joiners(void) {
    static const char *const stray[] = {
        "d\xE2\x80\x8Cm", "d\xE2\x80\x8D", "d\xE2\x80\x8C\n", "\xD0\xB4\xE2\x80\x8C\xD0\xBE", "e\xCC\x81\xE2\x80\x8Cx",
        "\xE1\xBA\xBF\xE2\x80\x8Cx", "d\xF3\xA0\x81\x81m", "a\xEF\xB8\x8F" "b", "1\xE2\x80\x8D" "2", " \xE2\x80\x8D" "b",
        "a\xE2\x83\x97\xE2\x80\x8D" "b", "a\xE2\x80\x8D\xE1\xB7\x84" "b", "a\xEF\xB8\xA0\xE2\x80\x8D" "b",
    };
    static const char *const needed[] = {
        "PDF\xE2\x80\x8C\xD9\x87\xD8\xA7", " \xE2\x80\x8D\xD9\x87", "\xD9\x87\xE2\x80\x8C", "\xE0\xA4\x95\xE0\xA5\x8D\xE2\x80\x8C\xE0\xA4\xB7",
        "1\xEF\xB8\x8F\xE2\x83\xA3", "\xC2\xA9\xEF\xB8\x8F", "\xE2\x9D\xA4\xEF\xB8\x8F", "e\xCC\x81", "e\xCD\x8F\xCC\x81",
        "\xC2\xA0\xE2\x80\x8D\xE0\xA5\x87", "-\xE2\x80\x8D\xE0\xA4\xBF",
    };

    for (size_t i = 0; i < sizeof stray / sizeof *stray; i++) {
        CHECK(draws(stray[i], "⬚"));
    }

    for (size_t i = 0; i < sizeof needed / sizeof *needed; i++) {
        CHECK(!draws(needed[i], "⬚"));
    }

    CHECK(draws(stray[0], "d\xE2\x80\x8C") && draws(stray[0], "m"));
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
    check_typing("/a.md", "```js\nf(", "```js\nf()");
    check_typing("/a.md", "```js\n// (", "```js\n// (");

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

static void test_colors_of_next_frame(void) {
    fake_file("/a.md", "p *a*\n\nq *b*\n\nr *c*\n\ns *d*\n");
    start("/a.md");
    fake.look_seconds = 1;
    CHECK(color_of('d') == color_of('s'));
    fake_finish_work();
    CHECK(color_of('d') != color_of('s'));
    fake.look_seconds = 0;
    stop();
}

static void test_installed_language(void) {
    Language *language = language_called("javascript");
    Language known = *language;
    language->installed = language->prepared = false;
    language->rules = NULL;
    fake_file("/a.md", "```js\nconst a = 1;\n```\n");
    start("/a.md");
    CHECK(color_of('c') == color_of('1'));
    *language = known;
    language_installed();
    CHECK(color_of('c') != color_of('1'));

    language->installed = language->prepared = false;
    language->rules = NULL;
    language_installed();
    CHECK(color_of('c') == color_of('1'));
    fake_file("/b.txt", "words\n");
    app_open("/b.txt");
    app_draw();
    *language = known;
    language_installed();
    app_command(COMMAND_FIRST_TAB);
    CHECK(color_of('c') != color_of('1'));
    stop();
}

static void test_installed_language_in_changes(void) {
    static const char *const names[] = {"javascript", "markdown"};

    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        Language *language = language_called(names[i]);
        Language known = *language;
        language->installed = language->prepared = false;
        language->rules = NULL;
        fake_file("/w/a.md", "```js\nconst a = 8;\n```\n");
        fake.committed = "```js\nconst a = 9;\n```\n";
        fake.compared = ":100644 100644 aa 00 M\na.md\n";
        start("/w");
        run_action("git: show changes");
        fake_finish_work();
        uint32_t in_list = color_of('8');
        app_open("/w/a.md");
        app_draw();
        fake_finish_work();
        click_bar(1);
        uint32_t above = color_of('9');
        CHECK(in_list == above);
        *language = known;
        language_installed();
        CHECK(color_of('9') != above);
        app_command(COMMAND_FIRST_TAB);
        CHECK(current_listing() && color_of('8') != in_list && color_of('9') != in_list);
        stop();
    }
}

static void undo_held(void) {
    app_command(COMMAND_UNDO);
}

static void redo_held(void) {
    app_command(COMMAND_REDO);
}

static void type_held(void) {
    app_command(COMMAND_SELECT_ALL);
    type("x");
}

static void delete_held(void) {
    app_command(COMMAND_SELECT_ALL);
    app_command(COMMAND_DELETE_LEFT);
}

static void paste_held(void) {
    app_command(COMMAND_SELECT_ALL);
    platform_copy("x", 1);
    app_command(COMMAND_PASTE);
}

static void reload_held(void) {
    fake_file("/a.txt", "x");
    app_set_active(true);
}

static void open_held(void) {
    app_open("/b.txt");
}

static void close_held(void) {
    CHECK(app_close_tab());
}

static void test_changing_during_drag(void) {
    void (*const changes[])(void) = {undo_held,  redo_held,   type_held, delete_held,
                                     paste_held, reload_held, open_held, close_held};

    for (size_t i = 0; i < sizeof changes / sizeof *changes; i++) {
        for (int clicks = 1; clicks <= 3; clicks++) {
            // The timer goes on scrolling while the mouse is held outside.
            for (int outside = 0; outside < 2; outside++) {
                fake_file("/a.txt", "");
                fake_file("/b.txt", "b");
                start("/b.txt");
                app_open("/a.txt");
                type("abcdefgh");
                app_command(COMMAND_SAVE);
                fake_finish_work();

                if (changes[i] == redo_held) {
                    type(" more");
                    app_command(COMMAND_UNDO);
                }

                Box box = app_cursor_box();
                float y = box.y + box.height / 2;
                app_mouse_down(box.x + 1, y, clicks, false);

                if (outside) {
                    app_mouse_drag(box.x + 1, 700);
                }

                uint64_t revision = app.left.editor.revision;
                changes[i]();
                CHECK(app.left.editor.revision != revision);
                Selection before = app.left.editor.selections[0];

                if (!outside) {
                    app_mouse_drag(app.left.x + 60, y);
                    app_mouse_drag(app.left.x + 60, 700);
                }

                fake_wait(0.1);
                Selection after = app.left.editor.selections[0];
                CHECK(after.anchor == before.anchor && after.head == before.head);
                type("y");
                app_draw();
                app_mouse_up();
                stop();
            }
        }
    }
}

static void test_colors(void) {
    fake_file("/a.txt", "return x;");
    start("/a.txt");

    for (int dark = 0; dark < 2; dark++) {
        app_set_dark(dark);
        const Theme *theme = theme_for(dark);
        CHECK(color_of('x') == theme->text && color_of('r') == theme->text);
    }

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

static void test_zoomed_sidebar(void) {
    fake_file("/project/twenty characters.c", "");
    fake_file("/project/a name that never fits beside the text.c", "");
    start("/project");

    for (int dragged = 0; dragged < 2; dragged++) {
        if (dragged) {
            drag(app.left.x, app.left.x + 33);
        }

        float before = app.left.x;
        float columns = (before - 24) / app.left.view.font.cell_width;

        for (int i = 0; i < 40; i++) {
            app_command(i < 5 ? COMMAND_ZOOM_OUT : i < 12 ? COMMAND_ZOOM_IN : i < 14 ? COMMAND_ZOOM_OUT : COMMAND_ZOOM_IN);

            if (app.left.x > 120 && app.left.x < 560) {
                CHECK(fabsf((app.left.x - 24) / app.left.view.font.cell_width - columns) < 0.2f);
                CHECK(shows("twenty characters.c") && !shows("beside the text"));
            }
        }

        // The text always keeps this much room.
        CHECK(app.font_size == 39 && app.left.view.width == 240);
        app_command(COMMAND_ZOOM_RESET);
        CHECK(app.left.x == before && app.font_size == 13);
    }

    float wide = app.left.x;
    app_resize(400, 300, 2);
    CHECK(app.left.x == 160);
    app_command(COMMAND_ZOOM_IN);
    app_command(COMMAND_ZOOM_IN);
    CHECK(app.left.x == 160);
    app_resize(800, 600, 2);
    CHECK(app.left.x > wide);
    app_resize(400, 300, 2);
    app_command(COMMAND_ZOOM_OUT);
    app_command(COMMAND_ZOOM_OUT);
    app_resize(800, 600, 2);
    CHECK(app.left.x == wide);

    app_command(COMMAND_ZOOM_IN);
    drag(app.left.x, 300);
    app_command(COMMAND_ZOOM_RESET);
    CHECK(app.left.x > 270 && app.left.x < 300);
    app_command(COMMAND_ZOOM_IN);
    CHECK(app.left.x == 300);
    stop();
}

static void test_zoom_without_file(void) {
    fake.folder = "/project";
    start(NULL);
    CHECK(fake.start_shown && app_allows(COMMAND_ZOOM_IN) && app_allows(COMMAND_ZOOM_OUT));
    app_command(COMMAND_ZOOM_IN);
    CHECK(app.font_size == 14);
    app_open("/project");
    CHECK(!current_tab() && app_allows(COMMAND_ZOOM_RESET) && !app_allows(COMMAND_SAVE));
    float before = app.left.x;
    app_command(COMMAND_ZOOM_IN);
    CHECK(app.font_size == 15 && app.left.x > before);
    app_command(COMMAND_ZOOM_RESET);
    CHECK(app.font_size == 13);
    stop();
}

static const char settings_path[] = "build/home/.swan/settings.toml";

static bool saved_as(const char *text) {
    const char *contents = fake_contents(settings_path);

    return text && contents ? strcmp(contents, text) == 0 : text == contents;
}

static void change_settings(const char *text) {
    if (text) {
        fake_file(settings_path, text);
    } else {
        platform_delete(settings_path);
    }

    fake_change("build/home/.swan");
}

// NULL if there is no dot. It has the message only while the mouse is on it.
static bool complains(const char *wanted) {
    const Frame *frame = app_draw();
    const DrawItem *dot = NULL;

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];
        dot = item->text_length == 3 && memcmp(frame->text + item->text, "●", 3) == 0 && item->y > 500 ? item : dot;
    }

    if (!dot) {
        return !wanted;
    }

    app_mouse_move(dot->x + 1, dot->y + 1);
    bool told = wanted && shows(wanted);
    app_mouse_leave();

    return told;
}

static void test_settings(void) {
    fake_file("/a.txt", "a");
    fake_file(settings_path, "font_size = 20\nappearance = \"dark\"\n");
    start("/a.txt");
    CHECK(app.font_size == 20 && app.left.view.font.cell_width == 12 && fake.appearance == DARK_APPEARANCE);

    change_settings("appearance = \"light\"\n");
    CHECK(app.font_size == 13 && fake.appearance == LIGHT_APPEARANCE && complains(NULL));

    static const struct {
        const char *text;
        const char *problem;
        float font_size;
        Appearance appearance;
    } wrong[] = {
        {"font_size = 20\nappearance =\n", "settings.toml: line 2: ", 13, LIGHT_APPEARANCE},
        {"font_size = 20\nappearance = 1\n", "settings.toml: line 2: appearance has to be \"system\", \"light\" or \"dark\"", 20,
         LIGHT_APPEARANCE},
        {"font_size = 41\nappearance = \"dark\"\n", "settings.toml: line 1: font_size has to be a number from 8 to 40", 13,
         DARK_APPEARANCE},
        {"font_size = 20\nfont = \"Menlo\"\n", "settings.toml: line 2: there is no setting called “font”", 20,
         SYSTEM_APPEARANCE},
    };

    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        change_settings("appearance = \"light\"\n");
        change_settings(wrong[i].text);
        CHECK(complains(wrong[i].problem));
        CHECK(app.font_size == wrong[i].font_size && fake.appearance == wrong[i].appearance);
    }

    CHECK(!complains("appearance has to be"));
    change_settings("appearance = \"dark\"\n");
    CHECK(complains(NULL) && fake.appearance == DARK_APPEARANCE);

    change_settings("font_size = 30\nappearance = \"dark\"\n");
    CHECK(app.font_size == 30);
    change_settings(NULL);
    CHECK(app.font_size == 13 && fake.appearance == SYSTEM_APPEARANCE && complains(NULL));

    fake_file(settings_path, "font_size = 10\n");
    app_set_active(true);
    CHECK(app.font_size == 10);
    stop();
}

static void test_opening_settings(void) {
    start(NULL);
    run_action("settings: open");
    CHECK(strcmp(current_path(), settings_path) == 0 && shows("# font_size: ") && shows("# theme: "));
    CHECK(!fake.modified && complains(NULL) && app.font_size == 13);

    app_command(COMMAND_DOCUMENT_END);
    type("font_size = 22\n");
    CHECK(app.font_size == 13);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(app.font_size == 22);
    type("x");
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(app.font_size == 22 && complains("settings.toml: "));
    app_command(COMMAND_DELETE_LEFT);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(complains(NULL));

    run_action("settings: open");
    CHECK(tab_count() == 1 && shows("font_size = 22"));
    stop();

    fake.writes_fail = true;
    start(NULL);
    run_action("settings: open");
    CHECK(fake.questions == 1 && tab_count() == 0 && strcmp(fake.last_detail, "The disk is full.") == 0);
    stop();
}

static void test_saving_zoom(void) {
    fake_file("/a.txt", "a");
    fake_file(settings_path, "# Mine\nfont_size = 13 # small\n\nappearance = \"dark\"\n");
    start("/a.txt");

    for (int i = 0; i < 20; i++) {
        app_command(COMMAND_ZOOM_IN);
        fake_wait(0.1);
        CHECK(app.font_size == 14 + (float)i && saved_as("# Mine\nfont_size = 13 # small\n\nappearance = \"dark\"\n"));
    }

    fake_wait(1);
    CHECK(saved_as("# Mine\nfont_size = 33 # small\n\nappearance = \"dark\"\n") && app.font_size == 33);
    app_command(COMMAND_ZOOM_RESET);
    CHECK(app_may_close() && saved_as("# Mine\nfont_size = 13 # small\n\nappearance = \"dark\"\n"));

    app_command(COMMAND_ZOOM_IN);
    change_settings("appearance = \"light\"\n");
    CHECK(app.font_size == 14 && fake.appearance == LIGHT_APPEARANCE);
    fake_wait(1);
    CHECK(saved_as("appearance = \"light\"\nfont_size = 14\n"));
    app_command(COMMAND_ZOOM_IN);
    change_settings("font_size = 30\n");
    fake_wait(1);
    CHECK(app.font_size == 30 && saved_as("font_size = 30\n"));

    change_settings("font_size = 30\nappearance = \n");
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    CHECK(app_may_close() && saved_as("font_size = 30\nappearance = \n") && app.font_size == 31);
    change_settings("font_size = 30\n");
    fake_wait(1);
    CHECK(saved_as("font_size = 31\n") && app.font_size == 31 && complains(NULL));

    change_settings("font_size = \"20\"\nappearance = \"light\"\n");
    CHECK(app.font_size == 31 && fake.appearance == LIGHT_APPEARANCE);
    app_command(COMMAND_ZOOM_IN);
    change_settings("font_size = \"20\"\nappearance = \"dark\"\n");
    fake_wait(1);
    CHECK(app.font_size == 32 && fake.appearance == DARK_APPEARANCE);
    CHECK(saved_as("font_size = \"20\"\nappearance = \"dark\"\n"));
    change_settings("font_size = 31\n");
    fake_wait(1);
    CHECK(saved_as("font_size = 32\n") && app.font_size == 32 && complains(NULL));

    app_command(COMMAND_ZOOM_IN);
    change_settings("font_size = 25\nappearance = 1\n");
    fake_wait(1);
    CHECK(app.font_size == 25 && saved_as("font_size = 25\nappearance = 1\n"));
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    CHECK(app.font_size == 26 && saved_as("font_size = 26\nappearance = 1\n") && complains("line 2: appearance has to be"));
    change_settings("font_size = 31\n");
    CHECK(app.font_size == 31 && complains(NULL));

    fake.writes_fail = true;
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    CHECK(saved_as("font_size = 31\n") && app.font_size == 32 && complains("The disk is full."));
    fake.writes_fail = false;
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    CHECK(saved_as("font_size = 33\n") && complains(NULL));
    stop();

    start(NULL);
    app_command(COMMAND_ZOOM_IN);
    app_command(COMMAND_ZOOM_OUT);
    fake_wait(1);
    CHECK(saved_as(NULL));
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    CHECK(strstr(fake_contents(settings_path), "# theme: ") && strstr(fake_contents(settings_path), "\nfont_size = 14\n"));
    stop();
}

static void test_slow_zoom(void) {
    fake_file("/a.txt", "a");
    fake_file(settings_path, "font_size = 13\n");
    start("/a.txt");
    fake.busy = true;
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    CHECK(is_saving_settings() && saved_as("font_size = 13\n"));

    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    fake.busy = false;
    fake_finish_work();
    CHECK(saved_as("font_size = 14\n") && app.font_size == 15);
    fake_wait(1);
    CHECK(saved_as("font_size = 15\n") && app.font_size == 15);

    fake.busy = true;
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    app_open(settings_path);
    app_command(COMMAND_DOCUMENT_END);
    type("appearance = \"dark\"\n");
    app_command(COMMAND_SAVE);
    CHECK(saved_as("font_size = 15\n") && fake.modified);
    fake.busy = false;
    fake_wait(1);
    CHECK(saved_as("font_size = 16\nappearance = \"dark\"\n") && !fake.modified && fake.questions == 0);
    CHECK(app.font_size == 16 && fake.appearance == DARK_APPEARANCE);

    type("# more\n");
    fake.busy = true;
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    fake_answer(DONT_SAVE);
    CHECK(app_close_tab() && tab_count() == 1);
    fake.busy = false;
    fake_wait(1);
    CHECK(saved_as("font_size = 17\nappearance = \"dark\"\n"));

    fake.busy = true;
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    app_command(COMMAND_ZOOM_IN);
    CHECK(!app_may_close() && !fake.quit);
    fake.busy = false;
    fake_finish_work();
    CHECK(fake.quit && app_may_close() && saved_as("font_size = 19\nappearance = \"dark\"\n"));
    stop();

    start(NULL);
    fake.busy = true;
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    run_action("settings: open");
    CHECK(tab_count() == 0 && saved_as(NULL));
    fake.busy = false;
    fake_finish_work();
    CHECK(strcmp(current_path(), settings_path) == 0 && shows("font_size = 14") && !fake.modified);
    stop();
}

static void test_canceled_save_as(void) {
    fake_file("/a.txt", "a");
    fake_file(settings_path, "font_size = 13\n");
    start("/a.txt");
    fake.busy = true;
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    fake_file(settings_path, "font_size = 20\n");
    fake_choose(settings_path);
    app_command(COMMAND_SAVE_AS);
    fake_file(settings_path, "font_size = 21 # changed\n");
    fake_answer(1);
    fake.busy = false;
    fake_finish_work();
    CHECK(strstr(fake.last_question, "changed on disk") && fake.modified && text_is("a"));
    fake_wait(5);
    CHECK(fake_contents("/recovery/1") && strstr(fake_contents("/recovery/1"), "settings.toml"));
    stop();
}

static void test_missing_settings_folder(void) {
    char home[] = "build/new-home-XXXXXX";
    char folder[64];
    CHECK(mkdtemp(home) && setenv("HOME", home, 1) == 0);
    snprintf(folder, sizeof folder, "%s/.swan", home);
    start(NULL);
    CHECK(access(folder, F_OK) == 0);
    stop();
    CHECK(rmdir(folder) == 0 && rmdir(home) == 0 && setenv("HOME", "build/home", 1) == 0);
}

static void test_zoom_in_open_settings(void) {
    fake_file("/a.txt", "a");
    fake_file(settings_path, "\xEF\xBB\xBF" "font_size = 13\n");
    start(settings_path);

    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    CHECK(saved_as("\xEF\xBB\xBF" "font_size = 14\n") && shows("font_size = 14") && !fake.modified);

    app_command(COMMAND_DOCUMENT_END);
    type("appearance = \"dark\"\n");
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    CHECK(saved_as("\xEF\xBB\xBF" "font_size = 15\n") && fake.modified);
    CHECK(shows("font_size = 15") && shows("appearance = \"dark\"") && fake.appearance == SYSTEM_APPEARANCE);

    app_open("/a.txt");
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    CHECK(saved_as("\xEF\xBB\xBF" "font_size = 16\n"));
    app_command(COMMAND_FIRST_TAB);
    CHECK(shows("font_size = 16") && shows("appearance = \"dark\"") && fake.modified);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(saved_as("\xEF\xBB\xBF" "font_size = 16\nappearance = \"dark\"\n") && fake.questions == 0);
    CHECK(app.font_size == 16 && fake.appearance == DARK_APPEARANCE && !fake.modified);

    app_command(COMMAND_DOCUMENT_END);
    type("# more\n");
    app_command(COMMAND_ZOOM_IN);
    app_command(COMMAND_SAVE);
    CHECK(!app_may_close());
    fake_wait(2);
    CHECK(saved_as("\xEF\xBB\xBF" "font_size = 17\nappearance = \"dark\"\n# more\n") && !fake.modified && fake.quit);
    stop();
}

#define THEMES "build/home/.swan/themes/"
#define NORD "name = \"Nord\"\n[dark]\nwindow.background = \"#2E3440\"\n"
#define PAPER "name = \"Paper\"\n[light]\nwindow.background = \"#F0F0E8\"\n[dark]\nwindow.background = \"#101010\"\n"

static void change_theme(const char *path, const char *text) {
    if (text) {
        fake_file(path, text);
    } else {
        platform_delete(path);
    }

    fake_change("build/home/.swan/themes");
}

static bool looks(uint32_t background, Appearance appearance) {
    return app_draw()->background == background && fake.appearance == appearance;
}

static void test_custom_themes(void) {
    uint32_t light = 0xFFFFFFFF;
    fake_file("/a.txt", "a");
    fake_file(settings_path, "theme = \"Nord\"\nappearance = \"light\"\n");
    fake_file(THEMES "nord.toml", NORD);
    fake_file(THEMES "notes.txt", "not a theme");
    fake_file(THEMES ".hidden.toml", "=");
    start("/a.txt");
    CHECK(looks(0x2E3440FF, DARK_APPEARANCE) && complains(NULL));

    change_theme(THEMES "nord.toml", "name = 'Nord'\n[dark]\nwindow.background = '#000001'\n");
    CHECK(looks(0x000001FF, DARK_APPEARANCE));
    change_theme(THEMES "nord.toml", "name = 'Nord'\n[dark]\nwindow.background = '#00'\n");
    CHECK(looks(0x000001FF, DARK_APPEARANCE) && complains("themes: nord.toml: line 3: “dark.window.background” has to"));
    change_theme(THEMES "nord.toml", NULL);
    CHECK(looks(light, LIGHT_APPEARANCE) && complains("themes: there is no theme called “Nord”"));
    CHECK(!complains("nord.toml"));
    change_theme(THEMES "nord.toml", NORD);
    CHECK(looks(0x2E3440FF, DARK_APPEARANCE) && complains(NULL));

    change_theme(THEMES "copy.toml", NORD);
    CHECK(looks(light, LIGHT_APPEARANCE) && complains("themes: copy.toml: nord.toml has the name “Nord” too"));
    CHECK(complains("themes: nord.toml: copy.toml has the name “Nord” too"));
    change_theme(THEMES "copy.toml", PAPER);
    CHECK(looks(0x2E3440FF, DARK_APPEARANCE) && complains(NULL));

    change_settings("theme = \"Paper\"\nappearance = \"light\"\n");
    CHECK(looks(0xF0F0E8FF, LIGHT_APPEARANCE));
    change_settings("theme = \"Paper\"\nappearance = \"dark\"\n");
    CHECK(fake.appearance == DARK_APPEARANCE);
    app_set_dark(true);
    CHECK(app_draw()->background == 0x101010FF);
    app_set_dark(false);

    change_theme(THEMES "swan.toml", "name = \"Swan\"\n[dark]\n");
    CHECK(complains("themes: swan.toml: “Swan” is Swan’s own theme"));
    change_theme(THEMES "swan.toml", "name = \"Other\"\n");
    CHECK(complains("themes: swan.toml: it needs [dark] or [light]"));
    change_theme(THEMES "swan.toml", NULL);
    CHECK(complains(NULL));
    stop();

    fake_file("/a.txt", "a");
    fake_file(settings_path, "theme = \"Nord\"\n");
    fake_file(THEMES "nord.toml", "name = ");
    start("/a.txt");
    CHECK(looks(light, SYSTEM_APPEARANCE) && complains("themes: nord.toml: ") && complains("no theme called “Nord”"));
    stop();
}

static void test_choosing_theme(void) {
    uint32_t light = 0xFFFFFFFF;
    fake_file("/a.txt", "a");
    fake_file(settings_path, "font_size = 13 # mine\n");
    fake_file(THEMES "nord.toml", NORD);
    fake_file(THEMES "paper.toml", PAPER);
    start("/a.txt");

    int before = fake.appearances;
    run_action("theme");
    CHECK(fake.appearances == before && shows("Choose") && shows("Nord") && shows("Paper") && shows("Swan") && !shows("workspace"));
    CHECK(looks(light, SYSTEM_APPEARANCE));
    app_key(KEY_UP, 0);
    CHECK(looks(0xF0F0E8FF, SYSTEM_APPEARANCE));
    app_key(KEY_UP, 0);
    CHECK(looks(0x2E3440FF, DARK_APPEARANCE));
    change_theme(THEMES "nord.toml", "name = 'Nord'\n[dark]\nwindow.background = '#000001'\n");
    CHECK(looks(0x000001FF, DARK_APPEARANCE) && shows("Paper"));
    app_key(KEY_ESCAPE, 0);
    CHECK(!has_panel() && looks(light, SYSTEM_APPEARANCE));
    fake_wait(1);
    CHECK(saved_as("font_size = 13 # mine\n"));

    run_action("theme");
    type("pap");
    CHECK(looks(0xF0F0E8FF, SYSTEM_APPEARANCE));
    type("x");
    CHECK(looks(light, SYSTEM_APPEARANCE) && app_key(KEY_ENTER, 0) && has_panel());
    app_command(COMMAND_DELETE_LEFT);
    app_mouse_down(400, 500, 1, false);
    app_mouse_up();
    CHECK(!has_panel() && looks(light, SYSTEM_APPEARANCE));

    run_action("theme");
    type("nor");
    app_key(KEY_ENTER, 0);
    CHECK(!has_panel() && looks(0x000001FF, DARK_APPEARANCE));
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    CHECK(saved_as("font_size = 14 # mine\ntheme = \"Nord\"\n") && looks(0x000001FF, DARK_APPEARANCE));

    run_action("theme: light");
    CHECK(looks(0x000001FF, DARK_APPEARANCE));
    run_action("theme: choose");
    type("paper");
    app_key(KEY_ENTER, 0);
    CHECK(looks(0xF0F0E8FF, LIGHT_APPEARANCE));
    CHECK(app_may_close() && saved_as("font_size = 14 # mine\ntheme = \"Paper\"\nappearance = \"light\"\n"));
    run_action("theme: dark");
    CHECK(fake.appearance == DARK_APPEARANCE);
    run_action("theme: system");
    CHECK(fake.appearance == SYSTEM_APPEARANCE);

    run_action("theme: choose");
    type("nor");
    app_key(KEY_ENTER, 0);
    change_settings("theme = \"Swan\"\n");
    fake_wait(1);
    CHECK(saved_as("theme = \"Swan\"\n") && looks(light, SYSTEM_APPEARANCE));
    stop();
}

static void test_theme_in_open_settings(void) {
    fake_file(settings_path, "theme = \"Swan\" # mine\n");
    fake_file(THEMES "nord.toml", NORD);
    start(settings_path);
    app_command(COMMAND_DOCUMENT_END);
    type("# more\n");
    run_action("theme: dark");
    run_action("theme: choose");
    type("nord");
    app_key(KEY_ENTER, 0);
    fake.writes_fail = true;
    fake_wait(1);
    CHECK(complains("Couldn’t save the settings. The disk is full.") && looks(0x2E3440FF, DARK_APPEARANCE));
    fake.writes_fail = false;
    run_action("theme: light");
    fake_wait(1);
    CHECK(saved_as("theme = \"Nord\" # mine\nappearance = \"light\"\n") && complains(NULL));
    CHECK(fake.modified && shows("theme = \"Nord\" # mine") && shows("appearance = \"light\"") && shows("# more"));
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(!fake.modified && fake.questions == 0 && looks(0x2E3440FF, DARK_APPEARANCE));
    stop();
}

static void delete_first_line(void) {
    app_command(COMMAND_DOCUMENT_START);
    app_command(COMMAND_DELETE_LINE);
}

static void test_theme_beside_unfinished_settings(void) {
    fake_file(settings_path, "font_size = 14\n");
    start(settings_path);
    type("x =\n");
    run_action("theme: light");
    fake_wait(1);
    CHECK(saved_as("font_size = 14\nappearance = \"light\"\n") && !shows("light") && fake.modified);
    delete_first_line();
    type("# note\n");
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(saved_as("# note\nfont_size = 14\nappearance = \"light\"\n") && !fake.modified && fake.questions == 0);
    CHECK(fake.appearance == LIGHT_APPEARANCE && shows("appearance = \"light\""));

    app_command(COMMAND_DOCUMENT_START);
    type("x =\n");
    run_action("theme: dark");
    app_command(COMMAND_ZOOM_IN);
    fake_answer(CANCEL);
    CHECK(!app_may_close() && saved_as("# note\nfont_size = 15\nappearance = \"dark\"\n"));
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(saved_as("x =\n# note\nfont_size = 14\nappearance = \"light\"\n") && fake.appearance == DARK_APPEARANCE);
    delete_first_line();
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(saved_as("# note\nfont_size = 15\nappearance = \"dark\"\n") && fake.appearance == DARK_APPEARANCE);

    app_command(COMMAND_DOCUMENT_START);
    type("x =\n");
    run_action("theme: light");
    fake_wait(1);
    change_settings("appearance = \"dark\"\n");
    CHECK(fake.appearance == DARK_APPEARANCE);
    delete_first_line();
    fake_answer(0);
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(saved_as("# note\nfont_size = 15\nappearance = \"dark\"\n"));
    stop();
}

static void save_settings_tab(const char *text) {
    app_command(COMMAND_SELECT_ALL);
    type(text);
    app_command(COMMAND_SAVE);
    fake_finish_work();
}

static void test_newer_settings_in_the_tab(void) {
    fake_file(settings_path, "font_size = 14\nappearance = \"system\"\n");
    start(settings_path);
    app_command(COMMAND_SELECT_ALL);
    type("font_size = ");
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    app_command(COMMAND_ZOOM_IN);
    run_action("theme: light");
    fake_wait(1);
    CHECK(saved_as("font_size = 16\nappearance = \"light\"\n"));
    save_settings_tab("font_size = 20\n");
    CHECK(saved_as("font_size = 20\nappearance = \"light\"\n") && app.font_size == 20 && !fake.modified);

    type("x =\n");
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    save_settings_tab("x =\n");
    save_settings_tab("font_size = 99\n");
    CHECK(saved_as("font_size = 99\n"));

    save_settings_tab("appearance = \"dark\"\n");
    type("x =\n");
    run_action("theme: light");
    fake_wait(1);
    fake_answer(DONT_SAVE);
    run_action("workspace: reload");
    CHECK(shows("appearance = \"light\"") && !fake.modified);
    save_settings_tab("appearance = \"dark\"\n");
    CHECK(saved_as("appearance = \"dark\"\n") && fake.appearance == DARK_APPEARANCE);
    stop();
}

static void test_choice_over_a_wrong_setting(void) {
    fake_file(settings_path, "appearance = \"purple\"\nfont_size = 14.12345\n");
    start(settings_path);
    type("x =\n");
    run_action("theme: light");
    app_command(COMMAND_ZOOM_IN);
    fake_wait(1);
    CHECK(saved_as("appearance = \"light\"\nfont_size = 15.12\n"));
    save_settings_tab("appearance = \"purple\"\nfont_size = 20\n");
    CHECK(saved_as("appearance = \"light\"\nfont_size = 20\n") && fake.appearance == LIGHT_APPEARANCE && complains(NULL));
    stop();
}

static void test_theme_that_only_the_tab_lacks(void) {
    fake_file(settings_path, "appearance = \"light\"\n");
    start(settings_path);
    delete_first_line();
    type("appearance = \"dark\"\n");
    run_action("theme: light");
    fake_wait(1);
    CHECK(shows("appearance = \"light\"") && !shows("dark"));
    app_command(COMMAND_SAVE);
    fake_finish_work();
    CHECK(saved_as("appearance = \"light\"\n") && fake.appearance == LIGHT_APPEARANCE);
    stop();
}

static void test_choosing_instead_of_missing_theme(void) {
    fake_file("/a.txt", "a");
    fake_file(settings_path, "theme = \"Gone\"\n");
    fake_file(THEMES "nord.toml", NORD);
    start("/a.txt");
    run_action("theme: choose");
    CHECK(looks(0xFFFFFFFF, SYSTEM_APPEARANCE));
    app_key(KEY_UP, 0);
    CHECK(looks(0x2E3440FF, DARK_APPEARANCE));
    stop();
}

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

            switch (random_number(&random) % 4) {
            case 0:
                type(text);
                break;
            case 1:
                app_command(asks ? COMMAND_UNDO : command);
                break;
            case 2:
                fake_file("/a.c", text);
                app_set_active(true);
                break;
            }

            app_mouse_drag(x, y);
            fake_wait(random_number(&random) % 2 ? 0 : 0.1);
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

static void fuzz_sidebar(uint64_t seed) {
    static const char *const paths[] = {"/w/a/b/c.txt", "/w/a/b/d/e.txt", "/w/a/f.c", "/w/é/漢字.txt", "/w/empty/",
                                        "/w/g.txt", "/w/a", "/w/a/b", "/w/.git/x", "/w/\xFF\x01\t.txt",
                                        "/w/a very long name that goes on for much longer than anything is wide.txt"};
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 11;
    fake_file(paths[0], "c");
    fake_file(paths[2], "int f;\n");
    fake_folder_link("/w/a/loop", "/w/a");
    fake.ignored = "./a";
    fake.folder = "/w";
    start("/w");

    for (int step = 0; step < 200; step++) {
        const char *path = paths[random_number(&random) % 11];
        float x = (float)(random_number(&random) % 260) - 10;
        float y = (float)(random_number(&random) % 300) - 10;
        fake_answer(random_number(&random) % 2 ? DONT_SAVE : CANCEL);

        switch (random_number(&random) % 16) {
        case 11:
            app_right_click(x, y);
            break;
        case 12:
            app_command((Command)(COMMAND_LEFT + random_number(&random) % COMMAND_GO_BACK));
            break;
        case 13:
            app_key(random_number(&random) % 2 ? KEY_ENTER : KEY_ESCAPE, 0);
            break;
        case 14:
            app_follow(x, y);
            break;
        case 15:
            app_mouse_down(x, y, 1, random_number(&random) % 2);
            app_mouse_drag(x, 3 * y);
            app_mouse_up();
            break;
        case 0:
            fake_file(path, "text");
            break;
        case 1:
            platform_delete(path);
            fake_change(random_number(&random) % 2 ? "/w" : "/w/a/b");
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

        // The command panel can close the workspace.
        if (!workspace_folder()) {
            app_open("/w");
        }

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

static size_t underlined(void) {
    const Frame *frame = app_draw();
    size_t steps = 0;

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];
        steps += item->height == 1 && item->width < 1 && item->color == theme_for(false)->error;
    }

    return steps;
}

static void test_problems_on_long_line(void) {
    char text[3001];
    memset(text, 'x', sizeof text - 1);
    text[sizeof text - 1] = 0;
    fake_file("/a.c", text);
    start("/a.c");
    begin_server("{\"textDocumentSync\":2}");
    const SaidProblem apart[] = {{0, 1000, 1010, 1, "near"}, {0, 2000, 2010, 1, "far"}, {0}};
    say_problems("file:///a.c", 1, apart);
    CHECK(underlined() == 0);
    CHECK(app_key(KEY_F8, 0) && underlined() > 0);
    CHECK(app_key(KEY_F8, 0) && underlined() > 0);
    app_command(COMMAND_DOCUMENT_END);
    CHECK(underlined() == 0);

    const SaidProblem across[] = {{0, 10, 2990, 1, "across"}, {0}};
    say_problems("file:///a.c", 1, across);
    app.left.view.scroll_x /= 2;
    CHECK(underlined() > 0);
    stop();
}

static void test_problems(void) {
    fake_file("/a.c", "int a = one;\nint b = two;\n");
    start("/a.c");
    begin_server("{\"textDocumentSync\":2}");
    const SaidProblem problems[] = {{0, 8, 11, 1, "one is unknown"}, {1, 8, 11, 2, "two is unknown"}, {0}};
    say_problems("file:///a.c", 1, problems);
    CHECK(shows("one is unknown") && !shows("two is unknown"));
    CHECK(app_key(KEY_DOWN, 0) && shows("two is unknown") && !shows("one is unknown"));

    CHECK(app_key(KEY_F8, 0) && cursor_offset() == 21 && shows("two is unknown"));
    CHECK(app_key(KEY_F8, 0) && cursor_offset() == 8 && shows("one is unknown"));
    CHECK(app_key(KEY_F8, MODIFIER_SHIFT) && cursor_offset() == 21);

    size_t open = app_draw()->count;
    CHECK(app_key(KEY_ESCAPE, 0) && app_draw()->count != open && cursor_offset() == 21);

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

    type("p");
    CHECK(say_suggestions(items) && app_key(KEY_TAB, 0));
    check_document("#use primes\nint a;\nprintf\nprimes");
    CHECK(cursor_offset() == strlen("#use primes\nint a;\nprintf\nprimes"));
    app_command(COMMAND_UNDO);
    check_document("int a;\nprintf\np");

    type("rintf");
    CHECK(say_suggestions(items) && shows("printf int") && app_key(KEY_ENTER, 0));
    check_document("int a;\nprintf\nprintf\n");

    app_command(COMMAND_SUGGEST);
    CHECK(say_suggestions(items) && shows("zebra") && app_key(KEY_ESCAPE, 0) && !shows("zebra"));
    CHECK(app_key(' ', MODIFIER_CONTROL) && say_suggestions(items) && shows("zebra"));
    CHECK(app_key(KEY_LEFT, 0) && !shows("zebra"));
    app_command(COMMAND_DOCUMENT_END);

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

// The value may bring its own quotes and the space before it, which an edit of its own then takes away.
static void test_suggested_values(void) {
    static const char after_space[] =
        "[{\"label\":\"\\\"light\\\"\",\"textEdit\":{\"newText\":\" = \\\"light\\\"\",\"range\":{\"start\":{\"line\":0,"
        "\"character\":8},\"end\":{\"line\":0,\"character\":8}}},\"additionalTextEdits\":[{\"newText\":\"\",\"range\":"
        "{\"start\":{\"line\":0,\"character\":5},\"end\":{\"line\":0,\"character\":8}}}]},{\"label\":\"\\\"dark\\\"\"}]";
    static const char in_quotes[] =
        "[{\"label\":\"\\\"dark\\\"\",\"textEdit\":{\"newText\":\"\\\"dark\\\"\",\"range\":{\"start\":{\"line\":0,"
        "\"character\":8},\"end\":{\"line\":0,\"character\":10}}}}]";
    fake_file("/a.toml", "");
    start("/a.toml");
    begin_server("{\"textDocumentSync\":1,\"completionProvider\":{\"triggerCharacters\":[\" \",\"\\\"\"]}}");
    type("theme");
    type(" ");
    type("=");
    type(" ");
    CHECK(say_suggestions(after_space) && shows("light") && shows("dark"));
    type("l");
    CHECK(shows("light") && !shows("dark") && app_key(KEY_ENTER, 0));
    CHECK(holds("theme = \"light\""));

    type("theme = ");
    type("\"");
    CHECK(say_suggestions(in_quotes) && shows("dark"));
    type("d");
    CHECK(shows("dark") && app_key(KEY_ENTER, 0) && holds("theme = \"dark\""));
    stop();
}

static void test_suggested_snippets(void) {
    static const char property[] =
        "[{\"label\":\"align-content\",\"insertTextFormat\":2,\"textEdit\":{\"newText\":\"align-content: $0;\",\"range\":"
        "{\"start\":{\"line\":0,\"character\":4},\"end\":{\"line\":0,\"character\":11}}}},{\"label\":\"all\","
        "\"insertTextFormat\":2,\"textEdit\":{\"newText\":\"all: $0;\",\"range\":{\"start\":{\"line\":0,\"character\":4},"
        "\"end\":{\"line\":0,\"character\":11}}}}]";
    static const char attribute[] =
        "[{\"label\":\"class\",\"insertTextFormat\":2,\"textEdit\":{\"newText\":\"class=\\\"$1\\\"\",\"range\":{\"start\":"
        "{\"line\":0,\"character\":3},\"end\":{\"line\":0,\"character\":4}}}}]";
    static const char call[] = "[{\"label\":\"call\",\"insertTextFormat\":2,\"insertText\":\"call(${2:b}, ${1:first})\"}]";
    fake_file("/a.css", "");
    start("/a.css");
    begin_server(suggesting);
    type("p { align-");
    type("c");
    CHECK(say_suggestions(property) && shows("align-content") && !shows("all"));
    CHECK(app_key(KEY_ENTER, 0));
    type("x");
    CHECK(holds("p { align-content: x;"));
    stop();

    fake_file("/a.html", "");
    start("/a.html");
    begin_server(suggesting);
    type("<p ");
    type("c");
    CHECK(say_suggestions(attribute) && app_key(KEY_ENTER, 0));
    type("a");
    type("\"");
    type(">");
    CHECK(holds("<p class=\"a\">"));
    stop();

    fake_file("/a.c", "");
    start("/a.c");
    begin_server(suggesting);
    type("c");
    CHECK(say_suggestions(call) && app_key(KEY_ENTER, 0));
    type("x");
    CHECK(holds("call(b, x)"));
    stop();
}

static void test_suggested_line_endings(void) {
    static const char *const items[] = {
        "[{\"label\":\"block\",\"insertTextFormat\":2,\"insertText\":\"{\\n  ${1:body}\\n}\",\"additionalTextEdits\":[{"
        "\"newText\":\"#use block\\n\",\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":0,"
        "\"character\":0}}}]}]",
        "[{\"label\":\"block\",\"insertTextFormat\":2,\"insertText\":\"{\\r\\n  ${1:body}\\r\\n}\","
        "\"additionalTextEdits\":[{\"newText\":\"#use block\\r\\n\",\"range\":{\"start\":{\"line\":0,\"character\":0},"
        "\"end\":{\"line\":0,\"character\":0}}}]}]",
    };
    static const struct {
        const char *file;
        const char *typed;
        const char *before_body;
        const char *after_body;
    } files[] = {
        {"int a;\r\n", "int a;\r\nb", "#use block\r\nint a;\r\n{\r\n  ", "\r\n}"},
        {"int a;\n", "int a;\nb", "#use block\nint a;\n{\n  ", "\n}"},
    };

    for (size_t i = 0; i < 4; i++) {
        char wanted[64];
        snprintf(wanted, sizeof wanted, "%sx%s", files[i / 2].before_body, files[i / 2].after_body);
        fake_file("/a.c", files[i / 2].file);
        start("/a.c");
        begin_server(suggesting);
        app_command(COMMAND_DOCUMENT_END);
        type("b");
        CHECK(say_suggestions(items[i % 2]) && app_key(KEY_ENTER, 0));
        Selection body = app.left.editor.selections[0];
        size_t place = strlen(files[i / 2].before_body);
        type("x");

        if (!holds(wanted) || selection_start(&body) != place || selection_end(&body) != place + strlen("body")) {
            fprintf(stderr, "case %zu: got \"%s\"\n", i, fake.clipboard);
            CHECK(false);
        }

        app_command(COMMAND_UNDO);
        app_command(COMMAND_UNDO);
        CHECK(holds(files[i / 2].typed));
        stop();
    }
}

static void test_no_suggestions_in_string(void) {
    fake_file("/a.html", "<script>let a = 'b';</script>\n");
    start("/a.html");
    begin_server(suggesting);
    app_command(COMMAND_DOCUMENT_START);

    for (int i = 0; i < 17; i++) {
        app_key(KEY_RIGHT, 0);
    }

    fake.look_seconds = 1;
    app_draw();
    type("x");
    type("y");
    type("z");
    CHECK(!say_suggestions("[{\"label\":\"xyzb\"}]"));
    fake.look_seconds = 0;
    stop();
}

static void test_suggestions_in_header(void) {
    static const char items[] = "[{\"label\":\"classes\"}]";
    fake_file("/a.h", "int a;\n");
    start("/a.h");
    begin_server(suggesting);
    app_command(COMMAND_DOCUMENT_END);
    type("@clas");
    CHECK(say_suggestions(items) && shows("classes"));
    type("s");
    CHECK(shows("classes") && app_key(KEY_ENTER, 0) && holds("int a;\n@classes"));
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

    app_mouse_move(x, y);
    fake_wait(0.5);
    app_mouse_move(x, y + 100);
    CHECK(say_result("textDocument/hover", answer) && !shows("intone"));

    const SaidProblem problems[] = {{0, 8, 11, 1, "unknown"}, {0}};
    say_problems("file:///a.c", 1, problems);
    app_mouse_move(x, y);
    fake_wait(0.5);
    CHECK(shows("unknown") && say_result("textDocument/hover", answer) && shows("unknownintone"));
    CHECK(app_key(KEY_ESCAPE, 0) && !shows("unknownintone"));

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

        app_mouse_move(x, next);
        fake_wait(0.5);
        app_mouse_move(x, popup);
        CHECK(say_result("textDocument/hover", "{\"contents\":\"next word\"}") && shows("first word"));

        app_mouse_move(x, next);
        fake_wait(0.5);
        CHECK(say_result("textDocument/hover", "{\"contents\":\"next word\"}"));
        CHECK(shows("next word") && !shows("first word"));

        app_mouse_move(x, y);
        fake_wait(1);
        CHECK(say_result("textDocument/hover", first) && shows("first word"));
        stop();
    }
}

static bool server_runs(void) {
    return fake_program_write("", 0);
}

// The definition has a name of three letters.
static void answer_definition(const char *path, int line, int character) {
    char answer[256];
    snprintf(answer, sizeof answer,
             "[{\"uri\":\"file://%s\",\"range\":{\"start\":{\"line\":%d,\"character\":%d},"
             "\"end\":{\"line\":%d,\"character\":%d}}}]",
             path, line, character, line, character + 3);
    CHECK(say_result("textDocument/definition", answer));
}

static void test_definition(void) {
    fake_file("/a.c", "int one;\nint a = one;\n");
    fake_file("/b.h", "\n\nint two;\n");
    fake_file("/c.h", "int three;\n");
    start("/a.c");
    app_resize(800, 600, 2);
    CHECK(app_key(KEY_F12, 0) && shows("No definition found."));
    begin_server(extras);
    float x;
    float y;
    point_at(7, 0, &x, &y);
    type("//");
    app_follow(x, y);
    answer_definition("/b.h", 2, 4);

    CHECK(strcmp(fake.title, "/b.h") == 0 && !fake.modified && tab_count() == 2 && fake.programs_started == 1);
    CHECK(cursor_offset() == 6 && shows("int two") && !shows("//int one"));

    CHECK(app_key(KEY_F12, 0));
    answer_definition("/c.h", 0, 4);
    CHECK(strcmp(fake.title, "/c.h") == 0 && tab_count() == 3 && cursor_offset() == 4);
    CHECK(app_key('-', MODIFIER_CONTROL) && strcmp(fake.title, "/b.h") == 0 && cursor_offset() == 9);
    CHECK(app_key('-', MODIFIER_CONTROL) && strcmp(fake.title, "/a.c") == 0 && fake.modified && cursor_offset() == 7);
    CHECK(app_key('-', MODIFIER_CONTROL) && cursor_offset() == 7);
    type("y");
    CHECK(shows("//int oyne"));

    app_command(COMMAND_DEFINE);
    answer_definition("/b.h", 2, 4);
    CHECK(strcmp(fake.title, "/b.h") == 0 && tab_count() == 3);
    app_command(COMMAND_DEFINE);
    answer_definition("/c.h", 0, 4);
    app_open("/b.h");
    CHECK(app_close_tab() && tab_count() == 2);
    app_open("/c.h");
    CHECK(app_key('-', MODIFIER_CONTROL) && strcmp(fake.title, "/b.h") == 0 && tab_count() == 3 && cursor_offset() == 9);
    type("x");
    CHECK(fake.modified && shows("int twox") && app_key('-', MODIFIER_CONTROL) && strcmp(fake.title, "/a.c") == 0);

    app_command(COMMAND_DEFINE);
    answer_definition("/missing.h", 0, 0);
    CHECK(shows("/missing.h") && tab_count() == 3 && strcmp(fake.title, "/a.c") == 0);
    CHECK(app_key(KEY_F12, 0) && say_result("textDocument/definition", "null") && shows("No definition found."));
    CHECK(fake.programs_started == 1 && fake.programs_stopped == 0);

    app_command(COMMAND_DEFINE);
    app_open("/c.h");
    answer_definition("/a.c", 0, 0);
    CHECK(strcmp(fake.title, "/c.h") == 0);
    stop();
}

static void test_same_file(void) {
    char text[4000] = "";

    for (int i = 0; i < 200; i++) {
        snprintf(text + strlen(text), sizeof text - strlen(text), "int n%d;\n", i);
    }

    fake_file("/a.c", text);
    fake_link("/private/a.c", "/a.c");
    start("/a.c");
    app_resize(800, 600, 2);
    begin_server(extras);

    // Servers follow links, so the answer has the other path of this file.
    app_command(COMMAND_RIGHT);
    app_command(COMMAND_DEFINE);
    answer_definition("/private/a.c", 150, 4);
    CHECK(tab_count() == 1 && shows("n150") && !shows("int n0;"));
    CHECK(app_key('-', MODIFIER_CONTROL) && cursor_offset() == 1 && shows("int n0;"));
    CHECK(app_key('-', MODIFIER_CONTROL) && cursor_offset() == 1);
    stop();
}

static void test_definition_elsewhere(void) {
    fake.folder = "/one";
    fake_file("/one/.clangd", "");
    fake_file("/two/.clangd", "");
    fake_file("/one/a.c", "int one;\n");
    fake_file("/two/b.c", "int two;\n");
    fake_file("/two/b.sh", "echo two\n");
    fake_file("/one/n.txt", "words\n");
    start("/one/a.c");
    begin_server(extras);
    app_command(COMMAND_DEFINE);
    answer_definition("/two/b.c", 0, 4);
    CHECK(strcmp(fake.title, "/two/b.c") == 0 && cursor_offset() == 4);
    CHECK(app_key('-', MODIFIER_CONTROL) && strcmp(fake.title, "/one/a.c") == 0 && fake.programs_started == 1);
    app_command(COMMAND_DEFINE);
    answer_definition("/two/b.sh", 0, 5);
    CHECK(strcmp(fake.title, "/two/b.sh") == 0 && cursor_offset() == 5);
    CHECK(fake.programs_started == 2 && fake.programs_stopped == 1 && strcmp(fake.program_folder, "/two") == 0);
    begin_server(extras);
    CHECK(app_key('-', MODIFIER_CONTROL) && strcmp(fake.title, "/one/a.c") == 0 && fake.programs_started == 3);
    begin_server(extras);
    app_command(COMMAND_DEFINE);
    answer_definition("/one/n.txt", 0, 2);
    CHECK(strcmp(fake.title, "/one/n.txt") == 0 && cursor_offset() == 2 && fake.programs_stopped == 2 && server_runs());

    app_open("/one");
    app_open("/two/b.c");
    CHECK(app_key('-', MODIFIER_CONTROL) && tab_count() == 1 && strcmp(current_path(), "/two/b.c") == 0);
    stop();
}

static size_t drawn_in(uint32_t color) {
    const Frame *frame = app_draw();
    size_t count = 0;

    for (size_t i = 0; i < frame->count; i++) {
        count += frame->items[i].text_length == 0 && frame->items[i].color == color;
    }

    return count;
}

static const char uses_of_one[] = "[{\"range\":{\"start\":{\"line\":0,\"character\":4},\"end\":{\"line\":0,\"character\":7}}},"
                                  "{\"range\":{\"start\":{\"line\":1,\"character\":10},\"end\":{\"line\":1,\"character\":13}},"
                                  "\"kind\":3},{}]";

static void test_uses(void) {
    static const char method[] = "textDocument/documentHighlight";
    uint32_t color = theme_for(false)->same_name;
    fake_file("/a.c", "int one;\nint two = one;\nint three = four;\n");
    fake_file("/b.h", "int one;\nint two = one;\n");
    start("/a.c");
    app_resize(800, 600, 2);
    app_set_dark(false);
    fake_wait(1);
    CHECK(app_key(KEY_RIGHT, MODIFIER_OPTION) && app_key(KEY_RIGHT, 0));
    fake_wait(1);

    begin_server("{\"textDocumentSync\":2,\"definitionProvider\":true,\"documentHighlightProvider\":true}");
    CHECK(drawn_in(color) == 0 && say_result(method, uses_of_one) && drawn_in(color) == 2 && selected() == 0);

    CHECK(app_key(KEY_RIGHT, 0) && app_key(KEY_RIGHT, 0) && app_key(KEY_RIGHT, 0) && drawn_in(color) == 2);
    fake_wait(1);
    CHECK(!say_result(method, uses_of_one));
    CHECK(app_key(KEY_RIGHT, 0) && drawn_in(color) == 0);
    fake_wait(1);
    CHECK(!say_result(method, uses_of_one));

    CHECK(app_key(KEY_LEFT, 0));
    fake_wait(0.05);
    CHECK(app_key(KEY_DOWN, 0));
    fake_wait(0.05);
    CHECK(!say_result(method, uses_of_one));
    fake_wait(0.05);
    CHECK(app_key(KEY_UP, 0) && say_result(method, uses_of_one) && drawn_in(color) == 0);
    fake_wait(0.1);
    CHECK(say_result(method, uses_of_one) && drawn_in(color) == 2);

    type("x");
    CHECK(drawn_in(color) == 0);
    fake_wait(1);
    CHECK(say_result(method, uses_of_one) && drawn_in(color) == 2 && app_key('z', MODIFIER_COMMAND) && drawn_in(color) == 0);

    float x;
    float y;
    point_at(11, 1, &x, &y);
    app_follow(x, y);
    answer_definition("/a.c", 0, 4);
    fake_wait(0.1);
    CHECK(cursor_offset() == 4 && selected() == 3 && say_result(method, uses_of_one) && drawn_in(color) == 2);
    app_mouse_up();
    app_follow(x, y);
    answer_definition("/b.h", 0, 4);
    CHECK(strcmp(fake.title, "/b.h") == 0 && selected() == 3 && drawn_in(color) == 0);
    fake_wait(0.1);
    CHECK(say_result(method, uses_of_one) && drawn_in(color) == 2);
    CHECK(app_key('a', MODIFIER_COMMAND) && drawn_in(color) == 0);
    fake_wait(1);
    CHECK(!say_result(method, uses_of_one));

    app_command(COMMAND_DEFINE);
    CHECK(say_result("textDocument/definition", "{\"uri\":\"file:///a.c\",\"range\":{\"start\":{\"line\":0,"
                                                "\"character\":0},\"end\":{\"line\":2,\"character\":0}}}"));
    CHECK(strcmp(fake.title, "/a.c") == 0 && cursor_offset() == 0 && selected() == 0);
    stop();
}

static void test_link(void) {
    static const char method[] = "textDocument/definition";
    uint32_t color = theme_for(false)->link;
    fake_file("/a.c", "#include \"folder/b.h\"\nint two = one + 1;\n");
    fake_file("/folder/b.h", "int one;\n");
    start("/a.c");
    app_resize(800, 600, 2);
    app_set_dark(false);
    begin_server(extras);
    float x;
    float y;
    float cell = 13 * 0.6f;
    point_at(11, 1, &x, &y);
    float height = app_cursor_box().height;

    app_mouse_move(x, y);
    CHECK(!say_result(method, "null"));
    app_hold_command(true);
    CHECK(!app_over_link() && drawn_in(color) == 0);
    answer_definition("/folder/b.h", 0, 4);
    CHECK(app_over_link() && drawn_in(color) == 1 && item_of("o", 2)->color == color && cursor_offset() == 0);
    app_mouse_move(x + cell, y);
    CHECK(app_over_link() && !say_result(method, "null"));
    app_hold_command(false);
    CHECK(!app_over_link() && drawn_in(color) == 0 && item_of("o", 2)->color != color);

    app_hold_command(true);
    app_mouse_move(x + 3 * cell, y);
    answer_definition("/folder/b.h", 0, 4);
    CHECK(!app_over_link());
    app_mouse_move(x, y);
    CHECK(say_result(method, "null") && !app_over_link());
    app_mouse_move(x - 5 * cell, y);
    answer_definition("/a.c", 1, 4);
    CHECK(app_over_link());
    app_mouse_leave();
    CHECK(!app_over_link());
    app_mouse_move(x, y);
    app_hold_command(true);
    answer_definition("/folder/b.h", 0, 4);
    CHECK(app_over_link() && app_key(KEY_DOWN, 0) && !app_over_link());
    app_mouse_move(x, y);
    answer_definition("/folder/b.h", 0, 4);
    app_set_active(false);
    CHECK(!app_over_link());
    app_set_active(true);

    app_mouse_move(x + 2 * cell, y - height);
    app_hold_command(true);
    answer_definition("/folder/b.h", 0, 4);
    const DrawItem *slash = item_of("/", 0);
    CHECK(app_over_link() && slash->color == color && item_of("\"", 0)->color != color && item_of("h", 0)->color == color);
    app_follow(x + 2 * cell, y - height);
    CHECK(strcmp(fake.title, "/folder/b.h") == 0 && cursor_offset() == 4 && selected() == 3 && !app_over_link());
    CHECK(!say_result(method, "null"));
    CHECK(app_key('-', MODIFIER_CONTROL) && strcmp(fake.title, "/a.c") == 0);

    app_mouse_move(x + 100 * cell, y);
    app_command(COMMAND_DOWN);
    app_command(COMMAND_DEFINE);
    Sent sent = take_sent();
    char answer[256];
    snprintf(answer, sizeof answer, "{\"id\":%d,\"result\":{\"uri\":\"file:///folder/b.h\"}}",
             request_id(sent_at(&sent, sent.count - 1)));
    free_sent(&sent);
    app_mouse_move(x, y);
    say(answer);
    CHECK(strcmp(fake.title, "/folder/b.h") == 0);
    stop();
}

static const char finds_references[] =
    "{\"textDocumentSync\":2,\"hoverProvider\":true,\"definitionProvider\":true,\"referencesProvider\":true}";

static void click_row(float row) {
    app_mouse_down(app.left.x + 100, app.left.y + VIEW_TOP + (row + 0.5f) * app.left.view.font.line_height, 1, false);
    app_mouse_up();
}

static void copy_all(void) {
    app_command(COMMAND_SELECT_ALL);
    app_command(COMMAND_COPY);
}

static bool lists_references(const char *all, const char *uses, bool uses_first) {
    bool answered = say_references(all, uses, uses_first);
    fake_finish_work();

    return answered;
}

static void test_references(void) {
    static const SaidPlace said_uses[] = {
        {"/w/src/b.c", 11, 4, 7}, {"/w/src/b.c", 2, 0, 3}, {"/w/src/b.c", 2, 6, 9}, {"/w/src/b.c", 5, 0, 3},
        {"/w/gone.c", 7, 0, 3}, {0},
    };
    static const SaidPlace said_all[] = {
        {"/w/src/b.c", 11, 4, 7}, {"/w/src/b.c", 2, 0, 3}, {"/w/src/b.c", 2, 6, 9}, {"/w/src/b.c", 5, 0, 3},
        {"/w/gone.c", 7, 0, 3}, {"/w/a.h", 0, 4, 7}, {"/w/a.c", 0, 4, 7}, {0},
    };
    char uses[PLACES_LIMIT];
    char all[PLACES_LIMIT];
    list_places(uses, said_uses);
    list_places(all, said_all);
    static const char expected[] = "gone.c\nNo such file.\n\nsrc/b.c\nl1\nl2\none + one;\nl4\nl5\none;\nl7\nl8\n\n"
                                   "l10\nl11\n    one;";
    fake_file("/w/.clangd", "");
    fake_file("/w/a.c", "int one;\nint two = one;\n");
    fake_file("/w/a.h", "int one;\n");
    fake_file("/w/src/b.c", "l1\nl2\none + one;\nl4\nl5\none;\nl7\nl8\nl9\nl10\nl11\n    one;\n");
    start("/w");
    app_open("/w/a.c");
    app_resize(1000, 700, 2);
    app_set_dark(false);
    begin_server(finds_references);
    const Theme *theme = theme_for(false);
    float x;
    float y;
    point_at(5, 0, &x, &y);

    app_follow(x, y);
    answer_definition("/w/a.h", 0, 4);
    CHECK(tab_count() == 1 && lists_references(all, uses, false) && tab_count() == 2);
    CHECK(strcmp(display_name(current_tab()), "one") == 0 && current_listing());
    CHECK(drawn_in(theme->same_name) == 4 && item_of("s", 0)->color == theme->muted && item_of("N", 0)->color == theme->muted);
    CHECK(shows("No such file.") && shows("812345678011121"));
    copy_all();
    CHECK(strcmp(fake.clipboard, expected) == 0);

    type("x");
    app_compose("x", 1, 1);
    CHECK(app_key(KEY_BACKSPACE, 0) && app_key(KEY_TAB, 0) && app_key('x', MODIFIER_COMMAND) && app_key('v', MODIFIER_COMMAND));
    CHECK(app_key('z', MODIFIER_COMMAND) && !app_allows(COMMAND_SAVE) && !app_allows(COMMAND_DEFINE));
    app_command(COMMAND_SAVE);
    run_action("workspace: reload");
    copy_all();
    CHECK(strcmp(fake.clipboard, expected) == 0 && !is_modified(current_tab()));

    app_command(COMMAND_DOCUMENT_START);
    CHECK(app_key(KEY_DOWN, 0) && app_key(KEY_DOWN, 0) && app_key(KEY_ENTER, 0));
    CHECK(strcmp(current_path(), "/w/src/b.c") == 0 && selected() == 3 && cursor_offset() == 6);
    CHECK(app_key('-', MODIFIER_CONTROL) && current_listing() && app_key(KEY_DOWN, 0) && app_key(KEY_ENTER, 0));
    CHECK(strcmp(current_path(), "/w/src/b.c") == 0 && cursor_offset() == 23);
    CHECK(app_key('-', MODIFIER_CONTROL) && app_key(KEY_DOWN, 0) && app_key(KEY_DOWN, 0) && app_key(KEY_UP, 0));

    click_row(15);
    CHECK(selected() == 3 && app_key('-', MODIFIER_CONTROL) && current_listing());
    click_row(3);
    CHECK(cursor_offset() == 6 && selected() == 3 && app_key('-', MODIFIER_CONTROL));
    click_row(4);
    CHECK(cursor_offset() == 0 && selected() == 0 && app_key('-', MODIFIER_CONTROL));
    float cell = app.left.view.font.cell_width;
    float left = view_text_left(&app.left.view, &app.left.editor);
    app_follow(app.left.x + left + 7.5f * cell, app.left.y + VIEW_TOP + 6.5f * app.left.view.font.line_height);
    CHECK(cursor_offset() == 12 && selected() == 3 && app_key('-', MODIFIER_CONTROL));
    click_row(2);
    click_row(40);
    CHECK(current_listing());
    click_row(1);
    CHECK(current_listing() && shows("/w/gone.c") && app_key(KEY_ESCAPE, 0));

    app_mouse_move(app.left.x + 100, app.left.y + VIEW_TOP + 6.5f * app.left.view.font.line_height);
    app_hold_command(true);
    fake_wait(1);
    CHECK(!app_over_text(app.left.x + 100, app.left.y + 100) && !app_over_link());
    CHECK(!say_result("textDocument/hover", "null"));
    CHECK(fabsf(app_cursor_box().y - (app.left.y + VIEW_TOP + 6 * app.left.view.font.line_height)) < 1);
    app_hold_command(false);
    app_mouse_leave();

    app_command(COMMAND_FIND);
    type("l11");
    CHECK(shows("l11") && drawn_in(theme->search_result) == 1 && app_key(KEY_ESCAPE, 0));

    CHECK(app_key('-', MODIFIER_CONTROL) && strcmp(current_path(), "/w/a.c") == 0 && cursor_offset() == 5);
    app_command(COMMAND_DEFINE);
    answer_definition("/w/a.c", 0, 4);
    size_t before = tab_count();
    CHECK(lists_references(all, list_places(uses, (SaidPlace[]){{"/w/a.c", 1, 10, 13}, {0}}), true) && tab_count() == before);
    CHECK(current_listing() && shows("a.c") && shows("int two = one;"));

    CHECK(app_key('-', MODIFIER_CONTROL) && strcmp(current_path(), "/w/a.c") == 0);
    app_command(COMMAND_DOCUMENT_START);
    type("//");
    app_command(COMMAND_LINE_END);
    app_command(COMMAND_LEFT);
    app_command(COMMAND_DEFINE);
    answer_definition("/w/a.c", 0, 6);
    CHECK(lists_references(all, list_places(uses, (SaidPlace[]){{"/w/a.c", 0, 6, 9}, {0}}), true) && shows("//int one;"));
    CHECK(app_key(KEY_ENTER, 0) && strcmp(current_path(), "/w/a.c") == 0);

    for (size_t i = 0; i < tab_count(); i++) {
        if (tab_at(i)->listing) {
            show_tab(tab_at(i));
        }
    }

    CHECK(current_listing() && app_close_tab() && !current_listing());
    app_open("/w/a.c");
    CHECK(app_key('-', MODIFIER_CONTROL) && strcmp(current_path(), "/w/a.c") == 0 && cursor_offset() == 9);
    fake_answer(DONT_SAVE);
    app_open("/w");
    CHECK(tab_count() == 0);
    stop();
}

static void define_on(size_t line) {
    app_command(COMMAND_DOCUMENT_START);

    for (size_t i = 0; i < line; i++) {
        app_command(COMMAND_DOWN);
    }

    app_command(COMMAND_LINE_END);
    app_command(COMMAND_LEFT);
    app_command(COMMAND_DEFINE);
}

static bool answer_references(size_t line) {
    SaidPlace said[] = {{"/w/b.c", line, 0, 3}, {"/w/link.c", 0, 0, 3}, {"/w/a.c", line, 4, 7}, {0}};
    char all[PLACES_LIMIT];
    char uses[PLACES_LIMIT];
    list_places(all, said);
    said[2] = (SaidPlace){0};

    return say_references(all, list_places(uses, said), false);
}

static void answer_uses(size_t line) {
    answer_definition("/w/a.c", line, 4);
    CHECK(answer_references(line));
}

static void find_uses(size_t line) {
    define_on(line);
    answer_uses(line);
}

static void drag_by(float x, float y, float right, float down) {
    app_mouse_down(x, y, 1, false);
    app_mouse_drag(x + right, y + down);
    app_mouse_up();
}

static void start_with_uses(void) {
    fake_file("/w/.clangd", "");
    fake_file("/w/a.c", "int one;\nint two;\n");
    fake_file("/w/b.c", "one;\ntwo;\n");
    fake_link("/w/link.c", "/w/a.c");
    fake_file("/other/c.txt", "");
    start("/w");
    app_open("/w/a.c");
    app_resize(1000, 600, 2);
    begin_server(finds_references);
    fake_finish_work();
}

static void test_end_of_a_list(void) {
    start_with_uses();
    find_uses(0);
    fake_finish_work();
    CHECK(current_listing());
    const View *view = &app.left.view;
    const Editor *editor = &app.left.editor;
    app_mouse_move(app.left.x + 100, app.left.y + 20);
    app_scroll(0, 1000);
    CHECK(view->scroll_y == 0 && scroll_handle(view, editor).height == 0);

    float row = view->font.line_height;
    size_t lines = buffer_line_count(editor->buffer);
    app_resize(1000, app.left.y + 3 * row, 2);
    app_scroll(0, 1000);
    CHECK(fabsf(view_line_top(view, lines) + VIEW_TOP - view->height) < 1);
    Box handle = scroll_handle(view, editor);
    CHECK(handle.height > 0 && fabsf(handle.y + handle.height - view->height) < 1);

    mark_listing(true);
    app_scroll(0, 1000);
    CHECK(shows("...") && fabsf(view_line_top(view, lines + 1) + VIEW_TOP - view->height) < 1);
    Tab *tab = current_tab();
    app_open("/w/b.c");
    CHECK(!shows("..."));
    show_tab(tab);
    CHECK(shows("..."));
    float end = view_line_top(view, lines);
    mark_listing(false);
    CHECK(!shows("...") && view_line_top(view, lines) == end);
    app_scroll(0, -1000);
    app_scroll(0, 1000);
    CHECK(fabsf(view_line_top(view, lines) + VIEW_TOP - view->height) < 1);

    app_scroll(0, -1000);
    CHECK(view->scroll_y == 0);
    drag_by(app.left.x + handle.x + 2, app.left.y + 1, 0, 1000);
    CHECK(fabsf(view_line_top(view, lines) + VIEW_TOP - view->height) < 1);
    app_resize(1000, 600, 2);
    CHECK(view->scroll_y == 0);

    app_open("/w/a.c");
    app_scroll(0, 1000);
    CHECK(view->scroll_y == (double)(buffer_line_count(editor->buffer) - 1) * (double)row);
    stop();
}

static void test_colors_of_many_files(void) {
    start_with_uses();
    app_command(COMMAND_DOCUMENT_END);
    type("// Z");
    fake_file("/w/b.c", "one;\ntwo; // Q\n");
    find_uses(0);
    fake_finish_work();
    CHECK(tab_count() == 2);
    uint32_t at_once = color_of('Z');
    CHECK(color_of('Z') == at_once);
    app_close_tab();
    find_uses(0);
    fake_finish_work();
    fake.look_seconds = 0.005;
    uint32_t plain = color_of(';');
    fake_finish_work();
    CHECK(color_of('Q') != plain && color_of('Z') == plain);
    fake_finish_work();
    fake.redraws = 0;
    fake_wait(0);
    CHECK(fake.redraws > 0);
    CHECK(color_of('Z') != plain);
    fake.look_seconds = 0;
    stop();
}

static void test_waiting_for_references(void) {
    start_with_uses();

    app_command(COMMAND_DOCUMENT_END);
    type("// unsaved");
    find_uses(0);
    CHECK(tab_count() == 1 && strcmp(current_path(), "/w/a.c") == 0);
    fake_finish_work();
    CHECK(tab_count() == 2 && text_begins("b.c\none;\ntwo;\n\nlink.c\nint one;\nint two;\n// unsaved"));
    CHECK(app_key('-', MODIFIER_CONTROL) && cursor_offset() == 7);

    find_uses(0);
    find_uses(1);
    fake_finish_work();
    CHECK(tab_count() == 3 && strcmp(display_name(current_tab()), "two") == 0 && app_close_tab());
    app_open("/w/a.c");
    find_uses(0);
    define_on(1);
    fake_finish_work();
    CHECK(!current_listing() && tab_count() == 2);
    answer_uses(1);
    fake_finish_work();
    CHECK(strcmp(display_name(current_tab()), "two") == 0 && tab_count() == 3);
    fake_answer(DONT_SAVE);
    stop();

    start_with_uses();
    find_uses(1);
    fake_file("/w/a.c", "new");
    app_set_active(true);
    CHECK(shows("new"));
    fake_finish_work();
    CHECK(current_listing() && text_begins("b.c\none;\ntwo;\n\nlink.c\nint one;\nint two;"));
    CHECK(app_key('-', MODIFIER_CONTROL) && strcmp(current_path(), "/w/a.c") == 0 && cursor_offset() == 3);
    stop();

    for (int i = 0; i < 2; i++) {
        start_with_uses();
        define_on(1);

        if (i == 1) {
            answer_definition("/w/a.c", 1, 4);
        }

        fake_file("/w/a.c", "// new\nint one;\nint two;\n// more\n");
        app_set_active(true);
        answer_uses(2);
        fake_finish_work();
        CHECK(current_listing() && strcmp(display_name(current_tab()), "two") == 0 && tab_count() == 2);
        CHECK(app_key('-', MODIFIER_CONTROL) && strcmp(current_path(), "/w/a.c") == 0 && cursor_offset() == 23);
        stop();
    }

    start_with_uses();
    define_on(1);
    Sent sent = take_sent();
    free_sent(&sent);
    fake_file("/w/a.c", "int one;\n");
    app_set_active(true);
    CHECK(!say_result("textDocument/definition", "null") && !has_popup());
    stop();

    // Work can end while a question is open.
    start_with_uses();
    app_command(COMMAND_DOCUMENT_END);
    type("// unsaved");
    find_uses(0);
    fake.while_asking = fake_finish_work;
    fake_answer(CANCEL);
    CHECK(!app_may_close() && !current_listing() && tab_count() == 1);
    fake_answer(DONT_SAVE);
    stop();

    for (int step = 0; step < 3; step++) {
        start_with_uses();
        define_on(0);

        for (int i = 0; i < 3; i++) {
            if (i == step) {
                app_command(COMMAND_COPY);
                app_command(COMMAND_ZOOM_IN);
                app_command(COMMAND_SAVE);
                CHECK(!app_key('q', MODIFIER_CONTROL));
                app_scroll(0, -10);
                app_mouse_move(500, 300);
                app_resize(1000, app.left.y + app.left.view.font.line_height, 2);
                Box handle = scroll_handle(&app.left.view, &app.left.editor);
                CHECK(handle.height > 0);
                drag_by(app.left.x + handle.x + 2, app.left.y + handle.y + 1, 0, 5);
                drag_by(app.left.x, app.left.y + 1, 20, 0);
            }

            if (i == 0) {
                answer_definition("/w/a.c", 0, 4);
            } else if (i == 1) {
                CHECK(answer_references(0));
            }
        }

        fake_finish_work();
        CHECK(current_listing() && tab_count() == 2);
        stop();
    }

    float x;
    float y;
    start_with_uses();
    point_at(5, 0, &x, &y);
    app_command(COMMAND_SIDEBAR);
    app_follow(x, y);
    app_mouse_up();
    answer_uses(0);
    CHECK(!app_key('q', MODIFIER_CONTROL));
    fake_finish_work();
    CHECK(current_listing());
    stop();

    for (int i = 0; i < 6; i++) {
        bool quits = i >= 3;
        int step = i % 3;
        start_with_uses();
        define_on(0);

        if (step > 0) {
            answer_definition("/w/a.c", 0, 4);
        }

        if (step > 1) {
            CHECK(answer_references(0));
        }

        app_command(COMMAND_SAVE);
        CHECK(quits ? !app_may_close() : app_close_tab() && tab_count() == 1);

        if (step == 0) {
            answer_definition("/w/a.c", 0, 4);
        }

        if (step < 2) {
            answer_references(0);
        }

        fake_finish_work();
        CHECK(fake.quit == quits && !current_listing() && tab_count() == (quits ? 1 : 0));
        stop();
    }

    start_with_uses();
    app_open("/w/b.c");
    app_command(COMMAND_SAVE);
    CHECK(app_close_tab() && tab_count() == 2);
    app_open("/w/a.c");
    find_uses(0);
    fake_finish_work();
    CHECK(current_listing() && tab_count() == 2);
    stop();

    start_with_uses();
    point_at(5, 0, &x, &y);
    app_mouse_down(x, y, 1, false);
    app_command(COMMAND_DEFINE);
    answer_uses(0);
    app_mouse_drag(x, y + app.left.view.font.line_height);
    app_mouse_up();
    fake_finish_work();
    CHECK(!current_listing());
    stop();

    start_with_uses();
    type("//");
    app_command(COMMAND_SAVE);
    app_command(COMMAND_SAVE_AS);
    find_uses(0);
    fake_choose(NULL);
    fake_finish_work();
    CHECK(!current_listing() && tab_count() == 1);
    stop();

    enum {
        OPEN,
        OPEN_AGAIN,
        OPEN_AND_RETURN,
        FROM_LIST,
        NEW,
        CLOSE,
        TYPE,
        TYPE_AND_UNDO,
        COMPOSE,
        CLICK,
        BACK,
        FIND,
        FIND_AND_RETURN,
        PANEL,
        PANEL_AND_RETURN,
        SIDEBAR,
        WORKSPACE,
        CASES
    };
    enum { DEFINING, FINDING, LISTING, STEPS };

    for (int i = 0; i < CASES * STEPS; i++) {
        int step = i % STEPS;
        start_with_uses();
        find_uses(1);
        fake_finish_work();
        CHECK(app_key('-', MODIFIER_CONTROL) && strcmp(current_path(), "/w/a.c") == 0);
        app_open("/w/b.c");
        app_open("/w/a.c");
        define_on(0);

        if (step > DEFINING) {
            answer_definition("/w/a.c", 0, 4);
        }

        if (step > FINDING) {
            CHECK(answer_references(0));
        }

        switch (i / STEPS) {
        case OPEN:
            app_open("/w/b.c");
            break;
        case OPEN_AGAIN:
            app_open("/w/a.c");
            break;
        case OPEN_AND_RETURN:
            app_open("/w/b.c");
            app_open("/w/a.c");
            break;
        case FROM_LIST:
            for (size_t j = 0; !current_listing(); j++) {
                show_tab(tab_at(j));
            }

            app_command(COMMAND_DOCUMENT_END);
            CHECK(app_key(KEY_ENTER, 0) && strcmp(current_path(), "/w/a.c") == 0);
            break;
        case NEW:
            app_command(COMMAND_NEW);
            break;
        case CLOSE:
            CHECK(app_close_tab() && tab_count() == 2);
            break;
        case TYPE:
            type("x");
            break;
        case TYPE_AND_UNDO:
            type("x");
            app_command(COMMAND_UNDO);
            break;
        case COMPOSE:
            app_compose("x", 1, 1);
            break;
        case CLICK:
            app_mouse_down(500, 300, 1, false);
            app_mouse_up();
            break;
        case BACK:
            CHECK(app_key('-', MODIFIER_CONTROL));
            break;
        case FIND:
            app_command(COMMAND_FIND);
            break;
        case FIND_AND_RETURN:
            app_command(COMMAND_FIND);
            app_command(COMMAND_CANCEL);
            break;
        case PANEL:
            app_command(COMMAND_PANEL);
            break;
        case PANEL_AND_RETURN:
            app_command(COMMAND_PANEL);
            app_command(COMMAND_CANCEL);
            break;
        case SIDEBAR:
            app_command(COMMAND_SIDEBAR);
            break;
        case WORKSPACE:
            app_open("/other");
            CHECK(tab_count() == 0);
            break;
        }

        size_t tabs = tab_count();
        const Tab *tab = current_tab();
        const Editor *editor = focused();
        size_t cursor = tab ? cursor_offset() : 0;

        if (step == DEFINING && server_runs()) {
            answer_definition("/w/a.c", 0, 4);
        }

        if (step < LISTING && server_runs()) {
            answer_references(0);
        }

        fake_finish_work();

        if (tab_count() != tabs || current_tab() != tab || focused() != editor || (tab && cursor_offset() != cursor)) {
            fprintf(stderr, "case %d, step %d\n", i / STEPS, step);
            CHECK(false);
        }

        fake_answer(DONT_SAVE);
        stop();
    }

    start_with_uses();
    find_uses(0);
    app_stop();
    fake_finish_work();
    fake_reset();
}

static void test_no_references(void) {
    static const SaidPlace said_own[] = {{"/w/a.c", 0, 4, 7}, {0}};
    static const SaidPlace said_use[] = {{"/w/a.c", 1, 10, 13}, {0}};
    char own[PLACES_LIMIT];
    char use[PLACES_LIMIT];
    list_places(own, said_own);
    list_places(use, said_use);
    fake_file("/w/.clangd", "");
    fake_file("/w/a.c", "int one;\nint two = one;\n");
    fake_file("/w/b.h", "int one;\n");
    start("/w/a.c");
    app_resize(1000, 600, 2);
    begin_server(finds_references);
    float x;
    float y;
    point_at(5, 0, &x, &y);

    app_follow(x, y);
    answer_definition("/w/a.c", 0, 4);
    CHECK(say_references(own, "[]", false) && tab_count() == 1 && selected() == 3 && cursor_offset() == 4);
    CHECK(!has_popup());

    app_command(COMMAND_DOCUMENT_END);
    app_follow(x + 7 * 13 * 0.6f, y + app_cursor_box().height);
    answer_definition("/w/b.h", 0, 4);
    CHECK(say_references(own, use, false) && strcmp(current_path(), "/w/b.h") == 0);
    CHECK(selected() == 3 && tab_count() == 2 && app_key('-', MODIFIER_CONTROL));

    app_command(COMMAND_DOCUMENT_START);
    app_follow(x, y);
    answer_definition("/w/a.c", 0, 4);
    CHECK(lists_references(own, use, false) && strcmp(fake.title, "one") == 0 && app_close_tab());
    app_open("/w/a.c");

    app_command(COMMAND_DOCUMENT_START);
    app_follow(x, y);
    answer_definition("/w/a.c", 0, 4);
    app_open("/w/b.h");
    say_references(own, own, false);
    fake_finish_work();
    CHECK(strcmp(current_path(), "/w/b.h") == 0 && !current_listing());
    stop();
}

static bool was_told(const Sent *sent, const char *method, const char *path) {
    char uri[256];
    snprintf(uri, sizeof uri, "file://%s", path);

    for (size_t i = 0; i < sent->count; i++) {
        yyjson_val *message = sent_at(sent, i);
        yyjson_val *document = yyjson_obj_get(yyjson_obj_get(message, "params"), "textDocument");

        if (is_call(message, method) && yyjson_equals_str(yyjson_obj_get(document, "uri"), uri)) {
            return true;
        }
    }

    return false;
}

static bool has_option(const Sent *sent, const char *path, const char *option) {
    for (size_t i = 0; i < sent->count; i++) {
        yyjson_val *settings = yyjson_obj_get(yyjson_obj_get(sent_at(sent, i), "params"), "settings");
        yyjson_val *command = yyjson_obj_get(yyjson_obj_get(settings, "compilationDatabaseChanges"), path);
        yyjson_arr_iter words = yyjson_arr_iter_with(yyjson_obj_get(command, "compilationCommand"));

        for (yyjson_val *word; (word = yyjson_arr_iter_next(&words));) {
            if (yyjson_equals_str(word, option)) {
                return true;
            }
        }
    }

    return false;
}

static void look_for_one(void) {
    static const SaidPlace here[] = {{"/w/src/a.c", 1, 4, 7}, {0}};
    char own[PLACES_LIMIT];
    app_command(COMMAND_DOCUMENT_END);
    app_command(COMMAND_LEFT);
    app_command(COMMAND_LEFT);
    app_command(COMMAND_DEFINE);
    answer_definition("/w/src/a.c", 1, 4);
    CHECK(say_references(list_places(own, here), "[]", false) && !current_listing());
}

static void test_references_without_project(void) {
    static const SaidPlace use[] = {{"/w/b.c", 2, 0, 3}, {0}};
    static const SaidProblem none[] = {{0}};
    char uses[PLACES_LIMIT];
    list_places(uses, use);
    fake_file("/w/src/a.c", "#include \"in/a.h\"\nint one;\n");
    fake_file("/w/src/in/a.h", "extern int one;\n");
    fake_file("/w/lib/x/lib.h", "int lib;\n");
    fake_file("/w/own/string.h", "int own;\n");
    fake_file("/w/own/more.h", "int more;\n");
    fake_file("/w/b.c", "  # include <x/lib.h>\n#include <more.h>\none;\n#include \"\n#include");
    fake_file("/w/c.c", "one1; one_; _one; on; phone;\n#import <imported.h>\n#import");
    fake_file("/w/other/imported.h", "int imported;\n");
    fake_file("/w/one.txt", "one");
    fake_file("/w/quiet.c", "// one \\\n one\n/* one\n * one **/ x = \"one \\\" one\"; y = '\\''; /**/ // one");
    fake_file("/w/late.c", "/**/ '\"' + 1'0 + one");
    fake_file("/w/.git/one.c", "one");
    start("/w");
    app_open("/w/src/a.c");
    app_resize(1000, 600, 2);
    begin_server(finds_references);
    fake_finish_work();
    Sent sent = take_sent();
    CHECK(has_option(&sent, "/w/src/a.c", "-iquote/w/src") && has_option(&sent, "/w/src/a.c", "-I/w/lib"));
    CHECK(has_option(&sent, "/w/src/a.c", "-I/w/other"));
    CHECK(has_option(&sent, "/w/src/a.c", "-idirafter/w/own") && has_option(&sent, "/w/src/a.c", "-xc"));
    free_sent(&sent);

    look_for_one();
    fake_finish_work();
    sent = take_sent();
    CHECK(was_told(&sent, "textDocument/didOpen", "/w/b.c") && was_told(&sent, "textDocument/didOpen", "/w/src/in/a.h"));
    CHECK(!was_told(&sent, "textDocument/didOpen", "/w/src/a.c") && !was_told(&sent, "textDocument/didOpen", "/w/c.c"));
    CHECK(!was_told(&sent, "textDocument/didOpen", "/w/quiet.c") && was_told(&sent, "textDocument/didOpen", "/w/late.c"));
    CHECK(!was_told(&sent, "textDocument/didOpen", "/w/.git/one.c") && has_option(&sent, "/w/b.c", "-I/w/lib"));
    free_sent(&sent);
    say_problems("file:///w/b.c", 1, none);
    say_problems("file:///w/b.c", 1, none);
    say_problems("file:///w/late.c", 1, none);
    sent = take_sent();
    CHECK(was_told(&sent, "textDocument/didClose", "/w/b.c") && was_told(&sent, "textDocument/didClose", "/w/late.c"));
    CHECK(!was_told(&sent, "textDocument/references", "/w/src/a.c"));
    free_sent(&sent);
    say_problems("file:///w/src/in/a.h", 1, none);
    CHECK(lists_references(uses, uses, false) && current_listing() && shows("b.c") && !has_popup());
    CHECK(app_close_tab() && strcmp(current_path(), "/w/src/a.c") == 0);

    look_for_one();
    fake_finish_work();
    CHECK(lists_references(uses, uses, false) && current_listing() && app_close_tab());
    fake_file("/w/b.c", "two;");
    platform_delete("/w/late.c");
    look_for_one();
    fake_finish_work();
    sent = take_sent();
    CHECK(!was_told(&sent, "textDocument/didOpen", "/w/b.c") && !was_told(&sent, "textDocument/didOpen", "/w/late.c"));
    CHECK(was_told(&sent, "textDocument/didOpen", "/w/src/in/a.h") && !has_option(&sent, "/w/src/in/a.h", "-I/w/lib"));
    free_sent(&sent);

    // The server still knows of a use in a file that has lost it, and of one in a file that is gone.
    static const SaidPlace lost[] = {{"/w/b.c", 2, 0, 3}, {"/w/late.c", 0, 17, 20}, {0}};
    list_places(uses, lost);
    say_problems("file:///w/src/in/a.h", 1, none);
    CHECK(lists_references(uses, uses, false) && !current_listing());
    fake_file("/w/b.c", "one;");
    static const SaidPlace back[] = {{"/w/b.c", 0, 0, 3}, {0}};
    list_places(uses, back);
    look_for_one();
    fake_finish_work();

    // Swan stops waiting for a server that never says that it has read a file.
    CHECK(!say_references(uses, uses, false));
    fake_wait(11);
    CHECK(lists_references(uses, uses, false) && current_listing() && app_close_tab());

    for (int i = 0; i < 4; i++) {
        look_for_one();

        if (i % 2) {
            fake_finish_work();
        }

        if (i < 2) {
            app_open("/w/b.c");
        } else {
            type(" ");
        }

        fake_wait(11);
        CHECK(!say_references(uses, uses, false) && !current_listing());
        app_open("/w/src/a.c");
        app_command(COMMAND_UNDO);
    }

    stop();
}

static void start_progress(const char *token) {
    char message[256];
    snprintf(message, sizeof message,
             "{\"id\":1,\"method\":\"window/workDoneProgress/create\",\"params\":{\"token\":\"%s\"}}", token);
    say(message);
}

static void say_progress(const char *token, const char *kind) {
    char message[256];
    snprintf(message, sizeof message,
             "{\"method\":\"$/progress\",\"params\":{\"token\":\"%s\",\"value\":{\"kind\":\"%s\"}}}", token, kind);
    say(message);
}

static void test_index_links(void) {
    fake_file("/w/a.c", "#include <named.h>\nint one;");
    fake_file("/w/src/b.txt", "int three;");
    fake_file("/w/src/real.h", "int real;");
    fake_file("/workspace/escape.c", "int two;");
    fake_link("/w/inside.c", "/w/src/b.txt");
    fake_link("/w/include/named.h", "/w/src/real.h");
    fake_link("/w/outside.c", "/workspace/escape.c");
    start("/w");
    app_open("/w/a.c");
    begin_server(finds_references);
    fake_finish_work();
    Sent sent = take_sent();
    CHECK(has_option(&sent, "/w/inside.c", "-I/w/include") && !has_option(&sent, "/w/src/b.txt", "-c"));
    CHECK(has_option(&sent, "/w/src/real.h", "-c") && has_option(&sent, "/w/include/named.h", "-c"));
    CHECK(!has_option(&sent, "/w/outside.c", "-xc"));
    free_sent(&sent);
    app_open("/w/outside.c");
    CHECK(strcmp(current_path(), "/w/outside.c") == 0);
    stop();
}

static void test_index_folder_links(void) {
    fake_file("/w/a.c", "#include <far.h>\nint one;");
    fake_file("/workspace/escape.c", "int two;");
    fake_file("/workspace/deep/far.h", "int far;");
    fake_folder_link("/w/outside", "/workspace");
    start("/w");
    app_open("/w/a.c");
    begin_server(finds_references);
    fake_finish_work();
    Sent sent = take_sent();
    CHECK(has_option(&sent, "/w/a.c", "-xc") && !has_option(&sent, "/w/a.c", "-I/w/outside/deep"));
    CHECK(!has_option(&sent, "/w/outside/escape.c", "-xc") && !has_option(&sent, "/w/outside/deep/far.h", "-xc"));
    free_sent(&sent);
    click_name("outside");
    click_name("escape.c");
    CHECK(strcmp(current_path(), "/w/outside/escape.c") == 0 && holds("int two;"));
    app_open("/w/outside/deep/far.h");
    CHECK(strcmp(current_path(), "/w/outside/deep/far.h") == 0 && holds("int far;"));
    stop();
}

static void test_index_linked_root(void) {
    fake_file("/real/a.c", "#include <near.h>\nint one;");
    fake_file("/real/src/b.c", "int two;");
    fake_file("/real/include/near.h", "int near;");
    fake_file("/far/c.c", "int three;");
    fake_folder_link("/link", "/real");
    fake_folder_link("/real/outside", "/far");
    start("/link");
    app_open("/link/a.c");
    begin_server(finds_references);
    fake_finish_work();
    Sent sent = take_sent();
    CHECK(has_option(&sent, "/link/a.c", "-I/link/include") && has_option(&sent, "/real/src/b.c", "-xc"));
    CHECK(!has_option(&sent, "/link/src/b.c", "-xc") && !has_option(&sent, "/real/outside/c.c", "-xc"));
    CHECK(!has_option(&sent, "/link/outside/c.c", "-xc") && !has_option(&sent, "/far/c.c", "-xc"));
    free_sent(&sent);
    stop();
}

// clangd's index drops what it reads by the name of a link.
static void test_index_links_inside(void) {
    fake_file("/w/one.c", "#include <own/deep/one.h>\n#include <x/two/two.h>\n#include <made/three.h>\nint one;");
    fake_file("/w/src/a.c", "int two;");
    fake_file("/w/src/deep/one.h", "int one;");
    fake_file("/w/src/two.h", "int two;");
    fake_file("/w/src/three.h", "int three;");
    // A folder without a file doesn't exist here.
    fake_file("/w/include/text.txt", "");
    fake_file("/w/lib/x/text.txt", "");
    fake_file("/w/lib/y/text.txt", "");
    fake_file("/w/build/include/text.txt", "");
    fake_folder_link("/w/again", "/w/src");
    fake_folder_link("/w/include/own", "/w/src");
    fake_folder_link("/w/lib/x/two", "/w/src");
    fake_folder_link("/w/lib/y/two", "/w/src");
    fake_folder_link("/w/build/include/made", "/w/src");
    fake.ignored = "./build";
    start("/w");
    app_open("/w/one.c");
    begin_server(finds_references);
    fake_finish_work();
    Sent sent = take_sent();
    CHECK(has_option(&sent, "/w/src/a.c", "-idirafter/w/include") && has_option(&sent, "/w/src/a.c", "-idirafter/w/lib"));
    CHECK(has_option(&sent, "/w/src/a.c", "-idirafter/w/build/include") && !has_option(&sent, "/w/src/a.c", "-idirafter/w/lib/y"));
    CHECK(has_option(&sent, "/w/src/deep/one.h", "-c") && !has_option(&sent, "/w/include/own/a.c", "-xc"));
    CHECK(!has_option(&sent, "/w/again/a.c", "-xc") && !has_option(&sent, "/w/lib/x/two/a.c", "-xc"));
    free_sent(&sent);
    stop();
}

static void test_names_of_system_headers(void) {
    fake_file("/w/a.c", "#include <alloca.h>\n#include <port.h>\n#include <linked.h>\n"
                        "#include <own.h>\n#include <zlib.h>\n#include <poll.h>\n#include <made.h>");
    fake_file("/w/compat/alloca.h", "#include <stdatomic.h>\n");
    fake_file("/w/compat/stdatomic.h", "");
    fake_file("/Library/Developer/CommandLineTools/usr/lib/clang/21/include/stdatomic.h", "");
    fake_file("/w/port/port.h", "");
    fake_file("/w/port/sys/time.h", "");
    fake_file("/w/linked/linked.h", "");
    fake_file("/w/other/types.h", "");
    fake_folder_link("/w/linked/sys", "/w/other");
    fake_file("/w/own/own.h", "");
    fake_file("/w/own/time.h.c", "");
    fake_file("/w/own/deep/time.h", "");
    fake_file("/w/events/poll.h", "");
    fake_file("/w/deps/zlib.h", "");
    fake_file("/w/build/made.h", "");
    fake_file("/w/build/stdio.h", "");
    fake.ignored = "./build";
    start("/w");
    app_open("/w/a.c");
    begin_server(finds_references);
    fake_finish_work();
    Sent sent = take_sent();
    static const char *const after[] = {"compat", "port", "linked", "build", "events"};
    static const char *const before[] = {"own", "deps"};
    char option[64];

    for (size_t i = 0; i < sizeof after / sizeof *after; i++) {
        snprintf(option, sizeof option, "-idirafter/w/%s", after[i]);
        CHECK(has_option(&sent, "/w/a.c", option));
    }

    for (size_t i = 0; i < sizeof before / sizeof *before; i++) {
        snprintf(option, sizeof option, "-I/w/%s", before[i]);
        CHECK(has_option(&sent, "/w/a.c", option));
    }

    CHECK(!has_option(&sent, "/w/a.c", "--no-system-header-prefix=alloca.h"));
    // The one of clang includes the next by its name, which is the project's.
    CHECK(has_option(&sent, "/w/a.c", "--no-system-header-prefix=stdatomic.h"));
    CHECK(has_option(&sent, "/w/a.c", "--no-system-header-prefix=port.h"));
    CHECK(!has_option(&sent, "/w/a.c", "--no-system-header-prefix=own.h"));
    free_sent(&sent);
    stop();
}

static void test_reading_ahead(void) {
    static const char token[] = "backgroundIndexProgress";
    static const SaidPlace use[] = {{"/w/b.c", 0, 0, 3}, {0}};
    static const SaidProblem none[] = {{0}};
    char uses[PLACES_LIMIT];
    list_places(uses, use);

    for (int i = 0; i < 3; i++) {
        bool early = i == 0;
        bool changed = i == 1;
        fake_folder_link("/w/src/loop", "/w/src");
        fake_file("/w/src/a.c", "int one;\nint one;\n");
        fake_file("/w/b.c", "one;");
        fake_file("/w/c.c", "one;");
        start("/w");
        app_open("/w/src/a.c");
        app_resize(1000, 600, 2);
        begin_server(finds_references);
        fake_finish_work();
        Sent sent = take_sent();
        CHECK(has_option(&sent, "/w/b.c", "-xc") && has_option(&sent, "/w/c.c", "-xc"));
        CHECK(!has_option(&sent, "/w/src/loop/a.c", "-xc"));
        CHECK(!was_told(&sent, "textDocument/didOpen", "/w/b.c"));
        yyjson_val *last = sent_at(&sent, sent.count - 1);
        CHECK(is_call(last, "workspace/symbol"));
        char answer[64];
        snprintf(answer, sizeof answer, "{\"id\":%d,\"result\":[]}", request_id(last));
        free_sent(&sent);

        say_progress(token, "end");
        start_progress(token);

        if (!early) {
            say(answer);
            say_progress("other", "end");
            say_progress(token, "begin");
            say_progress(token, "end");
        }

        if (changed) {
            fake_file("/w/c.c", "one; one;");
        }

        look_for_one();
        fake_finish_work();

        if (early || changed) {
            sent = take_sent();
            CHECK(was_told(&sent, "textDocument/didOpen", "/w/b.c") == early);
            CHECK(was_told(&sent, "textDocument/didOpen", "/w/c.c"));
            free_sent(&sent);
            say_problems("file:///w/b.c", 1, none);
            CHECK(!say_references(uses, uses, false));
            say_problems("file:///w/c.c", 1, none);
        }

        CHECK(lists_references(uses, uses, false) && current_listing() && shows("b.c"));

        CHECK(app_close_tab());
        app_open("/w/b.c");
        fake_finish_work();
        sent = take_sent();
        CHECK(!has_option(&sent, "/w/c.c", "-xc"));
        free_sent(&sent);
        stop();
    }
}

// What the server was told to read, but hasn't read yet.
static struct {
    char uris[16][64];
    size_t count;
} unread;

static void read_one(void) {
    static const SaidProblem none[] = {{0}};
    CHECK(unread.count > 0);
    say_problems(unread.uris[--unread.count], 1, none);
}

static void answer_with(yyjson_val *message, const char *result) {
    size_t size = strlen(result) + 64;
    char *answer = malloc(size);
    snprintf(answer, size, "{\"id\":%d,\"result\":%s}", request_id(message), result);
    say(answer);
    free(answer);
}

static void finish_index(yyjson_val *message) {
    start_progress("backgroundIndexProgress");
    answer_with(message, "[]");
    say_progress("backgroundIndexProgress", "begin");
    say_progress("backgroundIndexProgress", "end");
}

// Answers the next question about references before the server has read more.
static void answer_early(const char *places) {
    fake_wait(5);
    Sent sent = take_sent();

    for (size_t i = 0; i < sent.count; i++) {
        yyjson_val *message = sent_at(&sent, i);

        if (is_call(message, "textDocument/didOpen")) {
            yyjson_val *document = yyjson_obj_get(yyjson_obj_get(message, "params"), "textDocument");
            CHECK(unread.count < sizeof unread.uris / sizeof *unread.uris);
            snprintf(unread.uris[unread.count++], sizeof *unread.uris, "%s",
                     yyjson_get_str(yyjson_obj_get(document, "uri")));
        } else if (is_call(message, "textDocument/references")) {
            answer_with(message, places);
        } else if (is_call(message, "workspace/symbol")) {
            finish_index(message);
        }
    }

    free_sent(&sent);
    fake_finish_work();
}

// Returns how many questions about references there were.
static size_t read_all(const char *places) {
    static const SaidProblem none[] = {{0}};
    size_t questions = 0;

    while (unread.count > 0) {
        read_one();
    }

    for (bool busy = true; busy;) {
        busy = false;
        Sent sent = take_sent();

        for (size_t i = 0; i < sent.count; i++) {
            yyjson_val *message = sent_at(&sent, i);

            if (is_call(message, "textDocument/didOpen")) {
                yyjson_val *document = yyjson_obj_get(yyjson_obj_get(message, "params"), "textDocument");
                say_problems(yyjson_get_str(yyjson_obj_get(document, "uri")), 1, none);
                busy = true;
            } else if (is_call(message, "textDocument/references")) {
                answer_with(message, places);
                questions++;
                busy = true;
            } else if (is_call(message, "workspace/symbol")) {
                finish_index(message);
                busy = true;
            }
        }

        free_sent(&sent);
        fake_finish_work();
    }

    return questions;
}

enum { MANY = 330 };

// Some are in a folder of their own, which the search gets to later.
static void path_of_many(char path[32], size_t i) {
    snprintf(path, 32, i > 250 ? "/w/more/f%03zu.c" : "/w/f%03zu.c", i);
}

// The caller frees it. The first file is a.c.
static char *say_many(size_t first, size_t count) {
    size_t size = count * 160;
    char *text = malloc(size);
    size_t length = 0;

    for (size_t i = first; i < first + count; i++) {
        char path[32];

        if (i) {
            path_of_many(path, i);
        } else {
            strcpy(path, "/w/a.c");
        }

        length += (size_t)snprintf(text + length, size - length,
                                   "%s{\"uri\":\"file://%s\",\"range\":{\"start\":{\"line\":0,\"character\":%d},"
                                   "\"end\":{\"line\":0,\"character\":%d}}}%s",
                                   i > first ? "," : "[", path, i ? 0 : 4, i ? 3 : 7, i + 1 == first + count ? "]" : "");
    }

    return text;
}

static size_t listed_files(void) {
    size_t count = 0;
    size_t length = buffer_length(app.left.editor.buffer);
    char *text = malloc(length + 1);
    text[buffer_read(app.left.editor.buffer, 0, length, text)] = 0;

    for (const char *at = text; (at = strstr(at, ".c\n")); at++) {
        count++;
    }

    free(text);

    return count;
}

static bool shows_more(void) {
    app_command(COMMAND_DOCUMENT_END);
    app_scroll(0, -100000);

    return shows("...");
}

static void test_references_through_link(void) {
    static const SaidPlace here[] = {{"/link/a.c", 0, 4, 7}, {0}};
    static const SaidPlace use[] = {{"/link/a.c", 1, 0, 3}, {"/real/a.c", 1, 0, 3}, {"/real/b.c", 0, 0, 3}, {0}};
    static const SaidPlace other[] = {{"/real/a.c", 1, 0, 3}, {"/real/b.c", 0, 0, 3}, {0}};
    char own[PLACES_LIMIT];
    char uses[PLACES_LIMIT];
    list_places(own, here);

    for (int only_other = 0; only_other < 2; only_other++) {
        list_places(uses, only_other ? other : use);
        fake_file("/real/.clangd", "");
        fake_file("/real/a.c", "int one;\none;\n");
        fake_file("/real/b.c", "one;\n");
        fake_folder_link("/link", "/real");
        start("/link");
        app_open("/link/a.c");
        app_resize(1000, 600, 2);
        begin_server(finds_references);
        fake_finish_work();
        define_on(0);
        answer_definition("/link/a.c", 0, 4);
        CHECK(lists_references(only_other ? uses : own, uses, false) && current_listing() && listed_files() == 2);
        stop();
    }
}

#define TOOLS "/Library/Developer/CommandLineTools"

// The server reads the system's string.h instead of the one of the project, and doesn't say so.
static void test_names_in_hidden_headers(void) {
    static const struct {
        const char *include;
        const char *text; // NULL if it can't be read.
        bool ignored;
        bool dots;
    } cases[] = {
        {"string.h", "int one;", false, true},
        {"string.h", "// one", false, false},
        {"string.h", "int one;", true, true},
        {"string.h", NULL, true, true},
        {"other.h", "int one;", false, false},
        {"search.h", "int two;", false, true},
        {"arm_neon.h", "int two;", false, true},
        {"OpenGL/gl.h", "int two;", false, true},
        {"OpenGL/own.h", "int one;", false, false},
        {"sys/queue.h", "int one;", false, false},
    };
    static const SaidPlace use[] = {{"/w/b.c", 0, 0, 3}, {0}};
    char uses[PLACES_LIMIT];
    list_places(uses, use);

    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        char text[64];
        char path[64];
        snprintf(text, sizeof text, "#include <%s>\nint one;\n", cases[i].include);
        snprintf(path, sizeof path, "/w/compat/%s", cases[i].include);
        fake_file(TOOLS "/SDKs/MacOSX.sdk/usr/include/search.h", "");
        fake_file(TOOLS "/SDKs/MacOSX.sdk/usr/include/sys/queue.h", "");
        fake_file(TOOLS "/SDKs/MacOSX.sdk/System/Library/Frameworks/OpenGL.framework/Headers/gl.h", "");
        fake_file(TOOLS "/usr/lib/clang/21/include/arm_neon.h", "");
        fake_file("/w/src/a.c", text);
        fake_file("/w/b.c", "one;\n#include <x.h>\n#include \"compat/string.h\"\n");
        fake_file(path, cases[i].text ? cases[i].text : "");
        fake.unreadable = cases[i].text ? NULL : path;

        if (strcmp(cases[i].include, "sys/queue.h") == 0) {
            fake_file("/w/include/x.h", "");
            fake_folder_link("/w/include/sys", "/w/compat/sys");
        } else {
            fake_file("/w/compat/alloca.h", "");
        }

        fake.ignored = cases[i].ignored ? "./compat" : NULL;
        start("/w");
        app_open("/w/src/a.c");
        app_resize(1000, 600, 2);
        begin_server(finds_references);
        fake_finish_work();
        look_for_one();
        fake_finish_work();
        read_all(uses);
        CHECK(current_listing() && shows_more() == cases[i].dots);
        fake.unreadable = NULL;
        stop();
    }
}

static void test_many_references(void) {
    static const SaidPlace here[] = {{"/w/a.c", 0, 4, 7}, {0}};
    char own[PLACES_LIMIT];
    char *few = say_many(0, 6);
    char *all = say_many(0, MANY + 1);
    list_places(own, here);

    for (int step = 0; step < 11; step++) {
        bool leave = step == 1;
        bool large = step == 2;
        bool edited = step == 3;
        bool closed = step == 4;
        bool from_large = step == 5;
        bool parts = step == 6;
        bool locked = step == 7;
        bool foreign = step == 8;
        bool rest = step == 9;
        bool names_only = step == 10;
        bool misses = large || parts || locked || foreign || names_only;
        fake_file("/w/a.c", "int one;\n");

        for (size_t i = 1; i <= MANY; i++) {
            char path[32];
            path_of_many(path, i);
            fake_file(path, "one;\n");
        }

        if (large) {
            size_t size = 5 * 1024 * 1024;
            char *text = malloc(size + 1);
            memset(text, '\n', size);
            memcpy(text + size - 3, "one", 4);
            fake_file("/w/large.c", text);
            free(text);
        }

        // The files in the other folder then don't fit in the first part, or only those in a third one.
        for (int i = 0; i < (parts ? 160 : rest ? 100 : 0); i++) {
            char path[32];
            snprintf(path, sizeof path, "/w/other%03d.c", i);
            fake_file(path, "");
        }

        if (rest) {
            fake_file("/w/notes/a.txt", "one");
        }

        if (locked) {
            fake_file("/w/locked/one.c", "one;\n");
            fake.unreadable = "/w/locked";
        }

        if (names_only) {
            fake_file("/w/locked/one.c", "one;\n");
            fake.locked = "/w/locked";
        }

        if (foreign) {
            fake_file("/w/utf16.c", "\xFF\xFEone");
        }

        if (from_large) {
            // The server has the open file already, so nothing is missing, although Swan leaves out other files this
            // large.
            size_t size = 5 * 1024 * 1024;
            char *text = malloc(size + 1);
            memset(text, '\n', size);
            memcpy(text, "int one;", 8);
            text[size] = 0;
            fake_file("/w/a.c", text);
            free(text);
        }

        start("/w");
        app_open("/w/a.c");
        app_resize(1000, 600, 2);
        begin_server(finds_references);
        fake_finish_work();

        if (edited) {
            app_command(COMMAND_DOCUMENT_END);
            type("// unsaved");
        }

        read_all("[]");
        // The text is the same, but its new time makes the server read the file again.
        for (size_t i = 300; i <= 320; i++) {
            char path[32];
            path_of_many(path, i);
            fake_file(path, "one;\n");
        }

        app_command(COMMAND_DOCUMENT_START);
        app_command(COMMAND_LINE_END);
        app_command(COMMAND_LEFT);
        app_command(COMMAND_DEFINE);
        answer_definition("/w/a.c", 0, 4);
        CHECK(say_references(own, "[]", false) && !current_listing());

        answer_early(few);
        CHECK(current_listing() && listed_files() == 6 && shows_more());
        size_t tabs = tab_count();

        if (edited) {
            CHECK(text_begins("a.c\nint one;\n// unsaved"));
        }

        app_command(COMMAND_DOCUMENT_START);
        CHECK(app_key(KEY_DOWN, 0) && app_key(KEY_DOWN, 0));
        size_t cursor = cursor_offset();

        if (closed) {
            fake_answer(DONT_SAVE);
            close_tab(tab_at(0));
            CHECK(current_listing() && tab_count() == --tabs);
        }

        if (leave) {
            app_open("/w/a.c");
            fake_wait(30);
            unread.count = 0;
            CHECK(read_all(all) == 0 && tab_count() == tabs);
            show_tab(tab_at(tabs - 1));
            CHECK(listed_files() == 6 && shows_more());
        } else {
            CHECK(read_all(all) > 0 && listed_files() == MANY + 1 && tab_count() == tabs);
            CHECK(cursor_offset() == cursor && shows_more() == misses);
            fake_wait(30);
            CHECK(read_all(all) == 0);
        }

        if (edited) {
            CHECK(text_begins("a.c\nint one;\n// unsaved"));
        }

        CHECK(leave || (app_key('-', MODIFIER_CONTROL) && strcmp(current_path(), "/w/a.c") == 0));
        fake_answer(DONT_SAVE);
        stop();
    }

    free(few);
    free(all);
}

static float height_of_cursor(void) {
    app_draw();

    return app_cursor_box().y;
}

static void read_line_above(char text[32]) {
    const Buffer *buffer = app.left.editor.buffer;
    size_t start = buffer_line_start(buffer, buffer_line_at(buffer, cursor_offset()) - 1);
    text[buffer_read(buffer, start, 6, text)] = 0;
}

static void test_growing_list(void) {
    static const SaidPlace here[] = {{"/w/a.c", 0, 4, 7}, {0}};
    char own[PLACES_LIMIT];
    char *some = say_many(100, 40);
    char *all = say_many(0, MANY + 1);
    list_places(own, here);

    for (int step = 0; step < 3; step++) {
        bool scrolled = step == 1;
        bool changed = step == 2;
        fake_file("/w/a.c", "int one;\n");

        for (size_t i = 1; i <= MANY; i++) {
            char path[32];
            path_of_many(path, i);
            fake_file(path, "one;\n");
        }

        start("/w");
        app_open("/w/a.c");
        app_resize(1000, 600, 2);
        begin_server(finds_references);
        fake_finish_work();
        read_all("[]");

        // The text is the same, but its new time makes the server read the file again.
        for (size_t i = 300; i <= 320; i++) {
            char path[32];
            path_of_many(path, i);
            fake_file(path, "one;\n");
        }

        app_command(COMMAND_LINE_END);
        app_command(COMMAND_LEFT);
        app_command(COMMAND_DEFINE);
        answer_definition("/w/a.c", 0, 4);
        CHECK(say_references(own, "[]", false));
        answer_early(some);
        CHECK(current_listing() && listed_files() == 40);

        for (int i = 0; i < (scrolled ? 30 : 5); i++) {
            app_command(COMMAND_DOWN);
        }

        CHECK((app.left.view.scroll_y > 0) == scrolled);
        app_command(COMMAND_LINE_END);
        CHECK(app_key(KEY_LEFT, MODIFIER_SHIFT) && app_key(KEY_LEFT, MODIFIER_SHIFT));
        Selection before = app.left.editor.selections[0];
        float height = height_of_cursor();
        char file[32];
        char same_file[32];
        read_line_above(file);

        if (changed) {
            char path[32];
            snprintf(path, sizeof path, "/w/%.6s", file);
            fake_file(path, "one; // changed\n");
            read_one();
            answer_early(some);
            CHECK(listed_files() == 39);
            app_command(COMMAND_LINE_START);
            app_key(KEY_RIGHT, MODIFIER_SHIFT);
            app_key(KEY_RIGHT, MODIFIER_SHIFT);
            app_key(KEY_RIGHT, MODIFIER_SHIFT);
            app_key(KEY_RIGHT, MODIFIER_SHIFT);
            app_command(COMMAND_COPY);
            CHECK(atoi(fake.clipboard + 1) == atoi(file + 1) + 1);
            read_all(all);
            CHECK(listed_files() == MANY + 1);
            stop();
            continue;
        }

        CHECK(read_all(all) > 0 && listed_files() == MANY + 1);
        Selection after = app.left.editor.selections[0];
        CHECK(after.head > before.head && after.anchor - after.head == 2 && before.anchor - before.head == 2);
        CHECK(buffer_line_end(app.left.editor.buffer, buffer_line_at(app.left.editor.buffer, after.head)) == after.anchor);
        read_line_above(same_file);
        CHECK(height_of_cursor() == height && *file == 'f' && strcmp(file, same_file) == 0);
        stop();
    }

    free(some);
    free(all);
}

static Listing *list_from(int first, int last) {
    Listing *list = listing_new(LISTING_USES, "one", "/w");

    for (int i = first; i <= last; i++) {
        char path[32];
        snprintf(path, sizeof path, "/w/%02d.c", i);
        size_t source = listing_add_source(list, path, buffer_new(duplicate("one;"), 4), (FileStamp){0});
        listing_add_name(list, source, LINE_SAME);
        listing_add_code(list, source, 0, (ListedLine){.number = 1, .strong = true}, (Target){source, 0, true});
    }

    listing_finish(list);

    return list;
}

static void test_growing_short_list(void) {
    for (int first = 50; first >= 10; first -= 40) {
        start_with_uses();
        const View *view = &app.left.view;
        const Editor *editor = &app.left.editor;
        show_listing(list_from(58, 59));
        mark_listing(true);
        app_mouse_move(app.left.x + 100, app.left.y + 20);
        float height = height_of_cursor();
        renew_listing(list_from(first, 59));
        CHECK(height_of_cursor() == height && view->scroll_y > 0);
        mark_listing(false);
        CHECK(height_of_cursor() == height);

        double scrolled = view->scroll_y;
        Box handle = scroll_handle(view, editor);
        CHECK(handle.height > 0 && handle.y + handle.height <= view->height);
        app_scroll(0, 1000);
        CHECK(view->scroll_y == scrolled);
        app_scroll(0, -10);
        CHECK(view->scroll_y == scrolled - 10);
        app_scroll(0, -100000);
        CHECK(view->scroll_y == 0);
        app_scroll(0, 100000);
        CHECK(view->scroll_y < scrolled);

        renew_listing(list_from(59, 59));
        CHECK(view->scroll_y == 0);
        stop();
    }
}

static bool comes_before(const Sent *sent, const char *option, const char *other) {
    for (size_t i = 0; i < sent->count; i++) {
        char *said = yyjson_val_write(sent_at(sent, i), YYJSON_WRITE_NOFLAG, NULL);
        const char *first = strstr(said, option);
        const char *second = strstr(said, other);
        bool before = first && second && first < second;
        free(said);

        if (before) {
            return true;
        }
    }

    return false;
}

static void test_folder_with_two_names(void) {
    fake_file("/w/a.c", "#include <x.h>\n#include <own/y.h>\nint one;");
    fake_file("/w/include/x.h", "");
    fake_file("/w/src/y.h", "");
    fake_folder_link("/w/include/own", "/w/src");
    start("/w");
    app_open("/w/a.c");
    begin_server(finds_references);
    fake_finish_work();
    Sent sent = take_sent();
    CHECK(has_option(&sent, "/w/a.c", "-I/w/include") && !has_option(&sent, "/w/a.c", "-idirafter/w/include"));
    CHECK(has_option(&sent, "/w/a.c", "--no-system-header-prefix=own/y.h"));
    free_sent(&sent);
    stop();
}

// A link says that what it leads to matters, however deep that is.
static void test_headers_behind_links(void) {
    fake_file("/w/app/a.c", "#include <api.h>\n#include <own/x.h>\n#include <top/app/b.h>\nint one;");
    fake_file("/w/app/b.h", "");
    fake_file("/w/core/a/b/api.h", "");
    fake_file("/w/vendor/x/api.h", "");
    fake_file("/w/gen/x.h", "#include \"y.h\"\n");
    fake_file("/w/gen/out/y.h", "");
    fake_folder_link("/w/include", "/w/core/a/b");
    fake_folder_link("/w/z/own", "/w/gen");
    fake_folder_link("/w/z/top", "/w");
    fake_file("/w/z/text.txt", "");
    fake.ignored = "./gen";
    start("/w");
    app_open("/w/app/a.c");
    begin_server(finds_references);
    fake_finish_work();
    Sent sent = take_sent();
    CHECK(comes_before(&sent, "\"-I/w/include\"", "\"-I/w/vendor/x\""));
    CHECK(has_option(&sent, "/w/app/a.c", "-idirafter/w/z") && has_option(&sent, "/w/app/a.c", "-iquote/w/gen/out"));
    CHECK(!has_option(&sent, "/w/gen/x.h", "-c"));
    free_sent(&sent);
    stop();
}

static void test_ignored_code(void) {
    fake_file("/w/src/a.c", "#include <made.h>\n#include \"plain.h\"\n#include \"config.h\"\nint one;\n");
    fake_file("/w/in/deep/plain.h", "int plain;\n");
    fake_file("/w/build/made.h", "#include <more.h>\n");
    fake_file("/w/build/gen/more.h", "#include <made.h>\n#include <deep/most.h>\n");
    fake_file("/w/build/last/deep/most.h", "int most;\n");
    fake_file("/w/build/unused/unused.h", "#include \"copy.h\"\n");
    fake_file("/w/build/copies/copy.h", "int copy;\n");
    fake_file("/w/build/in/deep/plain.h", "int plain;\n");
    fake_file("/w/build/a.c", "int one;\n");
    fake_file("/w/build/config.h", "int config;\n");
    fake_file("/w/parts/config.h", "int other;\n");
    fake_file("/w/inner/.git/HEAD", "");
    fake_file("/w/inner/build/a.c", "int one;\n");
    fake.ignored = "./build";
    start("/w");
    app_open("/w/src/a.c");
    begin_server(finds_references);
    fake_finish_work();
    Sent sent = take_sent();
    CHECK(has_option(&sent, "/w/src/a.c", "-I/w/build") && has_option(&sent, "/w/src/a.c", "-I/w/build/gen"));
    CHECK(has_option(&sent, "/w/src/a.c", "-I/w/build/last") && has_option(&sent, "/w/src/a.c", "-iquote/w/in/deep"));
    CHECK(!has_option(&sent, "/w/src/a.c", "-iquote/w/build/in/deep"));
    CHECK(has_option(&sent, "/w/in/deep/plain.h", "-I/w/build"));
    CHECK(comes_before(&sent, "\"-iquote/w/build\"", "\"-iquote/w/parts\""));
    CHECK(!has_option(&sent, "/w/inner/build/a.c", "-I/w/build"));
    CHECK(!has_option(&sent, "/w/build/a.c", "-I/w/build") && !has_option(&sent, "/w/build/made.h", "-I/w/build"));
    free_sent(&sent);
    stop();
}

static void read_what_is_shown(void) {
    app_draw();
    fake_finish_work();
    app_draw();
    fake_finish_work();
}

// The colors of a line depend on all that is above it in its file.
static void test_colors_of_long_list(void) {
    enum { FILES = 24 };
    static const SaidPlace here[] = {{"/w/a.c", 0, 4, 7}, {0}};
    SaidPlace use[FILES + 1] = {{0}};
    char paths[FILES][16];
    char own[PLACES_LIMIT];
    char uses[PLACES_LIMIT];
    uint32_t comment = theme_for(false)->kinds[KIND_COMMENT];
    uint32_t plain = theme_for(false)->kinds[KIND_TEXT];

    for (int i = 0; i < FILES; i++) {
        char text[64];
        snprintf(paths[i], sizeof paths[i], "/w/b%02d.c", i);
        snprintf(text, sizeof text, "/*\n\n\n\n\none %c\n\n\n*/\n", 'A' + i);
        fake_file(paths[i], text);
        use[i] = (SaidPlace){paths[i], 5, 0, 3};
    }

    fake_file("/w/.clangd", "");
    fake_file("/w/a.c", "int one;\n");
    start("/w");
    app_open("/w/a.c");
    app_resize(1000, 600, 2);
    begin_server(finds_references);
    fake_finish_work();
    define_on(0);
    answer_definition("/w/a.c", 0, 4);
    list_places(uses, use);
    CHECK(say_references(list_places(own, here), uses, false));
    fake_finish_work();
    CHECK(current_listing() && listed_files() == FILES);
    read_what_is_shown();
    CHECK(color_of('A') == comment);

    // Its lines are those of the old text, so the new one can't say anything about them.
    fake_file(paths[FILES - 2], "int now;\n");
    app_command(COMMAND_DOCUMENT_END);
    CHECK(color_of('X') == plain);
    read_what_is_shown();
    CHECK(color_of('X') == comment && color_of('W') == plain);

    for (int i = 0; i < 3; i++) {
        app_command(COMMAND_PAGE_UP);
        read_what_is_shown();
    }

    // Only a text that was dropped has to be read again.
    fake_file(paths[FILES - 1], "int now;\n");
    fake_file(paths[0], "int now;\n");
    app_command(COMMAND_DOCUMENT_END);
    read_what_is_shown();
    CHECK(color_of('X') == plain && color_of('V') == comment);
    app_command(COMMAND_DOCUMENT_START);
    read_what_is_shown();
    CHECK(color_of('A') == comment);

    // The list can be gone before the texts are there.
    app_command(COMMAND_PAGE_DOWN);
    app_command(COMMAND_PAGE_DOWN);
    app_draw();
    CHECK(app_close_tab());
    fake_finish_work();
    stop();
}

// Another answer would take the place of a list that takes long to make, so that none is ever shown.
static void test_slow_list(void) {
    static const char *const others[] = {"/w/b.c", "/w/c.c", "/w/d.c", "/w/e.c"};
    static const SaidPlace here[] = {{"/w/a.c", 0, 4, 7}, {0}};
    static const SaidPlace use[] = {{"/w/b.c", 0, 0, 3}, {0}};
    char own[PLACES_LIMIT];
    char uses[PLACES_LIMIT];
    list_places(own, here);
    list_places(uses, use);
    fake_file("/w/a.c", "int one;\n");

    // Files that are written again after the start have a new time, so the server reads them again.
    for (int i = 0; i < 8; i++) {
        fake_file(others[i % 4], "one;\n");

        if (i == 3) {
            start("/w");
            app_open("/w/a.c");
            begin_server(finds_references);
            fake_finish_work();
            read_all("[]");
        }
    }

    app_command(COMMAND_LINE_END);
    app_command(COMMAND_LEFT);
    app_command(COMMAND_DEFINE);
    answer_definition("/w/a.c", 0, 4);
    CHECK(say_references(own, "[]", false));
    answer_early("[]");
    read_one();
    fake_wait(5);
    CHECK(say_references(uses, uses, false) && !current_listing());
    read_one();
    CHECK(say_references(uses, uses, false));
    read_one();
    fake.busy = true;
    fake_wait(15);
    fake.busy = false;
    CHECK(!say_references(uses, uses, false) && current_listing());
    fake_wait(4);
    CHECK(say_references(uses, uses, false) && unread.count == 1);
    read_all(uses);
    CHECK(listed_files() == 1 && !shows_more());
    stop();
}

static void test_headers(void) {
    fake_file("/w/a.c", "#include \"plain.h\"\n");
    fake_file("/w/plain.h", "int plain;\n");
    fake_file("/w/view.h", "#import <AppKit/AppKit.h>\n@interface View : NSView\n@end\n");
    start("/w");
    app_open("/w/a.c");
    begin_server(finds_references);
    fake_finish_work();
    Sent sent = take_sent();
    // With Objective-C in the list, Swan takes every header for it.
    CHECK(has_option(&sent, "/w/a.c", "-xc") && has_option(&sent, "/w/plain.h", "-xobjective-c"));
    CHECK(has_option(&sent, "/w/view.h", "-xobjective-c") && has_option(&sent, "/w/view.h", "-fobjc-arc"));
    free_sent(&sent);

    app_open("/w/view.h");
    CHECK(color_of('@') == theme_for(false)->kinds[KIND_KEYWORD]);
    sent = take_sent();
    CHECK(has_option(&sent, "/w/view.h", "-xobjective-c") && was_told(&sent, "textDocument/didOpen", "/w/view.h"));
    free_sent(&sent);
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

    app_follow(x + 5 * cell, y);
    answer_definition("/a.c", 0, 4);
    CHECK(cursor_offset() == 4 && selected() == 3);
    app_follow(x + 2 * cell, y + 2 * height);
    answer_definition("/a.c", 2, 11);
    CHECK(cursor_offset() == 35 && selected() == 3);
    CHECK(app_key('-', MODIFIER_CONTROL) && cursor_offset() == 35);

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

    app_follow(x + 5 * cell, y);
    answer_definition("/a.c", 2, 11);
    CHECK(cursor_offset() == 35 && app_key('-', MODIFIER_CONTROL) && cursor_offset() == 5);
    stop();
}

// The server has to ask for full texts.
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

    fake_file("/a.c", "int changed;\n");
    app_open("/a.c");
    check_told("file:///a.c", "int changed;\n");
    type("my ");
    app_open("/n.txt");
    app_open("/a.c");
    check_told("file:///a.c", "my int changed;\n");
    CHECK(app_key('i', MODIFIER_COMMAND) && say_result("textDocument/hover", "{\"contents\":\"again\"}") && shows("again"));
    CHECK(fake.programs_started == 1 && fake.programs_stopped == 0);

    fake_answer(SAVE);
    CHECK(app_close_tab() && tab_count() == 3);
    app_open("/n.txt");
    CHECK(server_runs());
    fake_finish_work();
    CHECK(tab_count() == 2 && strcmp(current_path(), "/n.txt") == 0 && fake.programs_stopped == 1 && !server_runs());
    app_open("/a.c");
    CHECK(fake.programs_started == 2 && app_close_tab() && fake.programs_stopped == 2 && tab_count() == 2);
    stop();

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

static void find_programs(void) {
    fake.found_programs();
}

static void test_server_for_several(void) {
    const char *const mixed[] = {"/a.c", "/b.py", "/c.c", "/one/d.c", "/two/e.c", "/one/f.c"};
    fake_file("/a.c", "a");
    fake_file("/b.py", "b");
    fake_file("/c.c", "c");
    fake_file("/one/.clangd", "");
    fake_file("/two/.clangd", "");
    fake_file("/one/d.c", "d");
    fake_file("/two/e.c", "e");
    fake_file("/one/f.c", "f");
    fake_file("/n.txt", "n");
    fake_file_bytes("/bad.txt", "\xFF\xFE", 2);
    start("/n.txt");
    app_open_all(mixed, 6);
    CHECK(tab_count() == 7 && fake.programs_started == 1 && fake.programs_stopped == 0 && server_runs());

    app_open_all((const char *[]){"/b.py", "/a.c"}, 2);
    CHECK(strcmp(current_path(), "/a.c") == 0 && fake.programs_started == 1 && fake.programs_stopped == 0);
    app_open_all((const char *[]){"/b.py", "/n.txt"}, 2);
    CHECK(strcmp(current_path(), "/n.txt") == 0 && fake.programs_started == 1 && fake.programs_stopped == 0);
    app_open_all((const char *[]){"/a.c", "/b.py"}, 2);
    CHECK(strcmp(current_path(), "/b.py") == 0 && fake.programs_started == 2 && fake.programs_stopped == 1);
    app_open_all((const char *[]){"/bad.txt"}, 1);
    CHECK(strcmp(current_path(), "/b.py") == 0 && fake.programs_started == 2 && server_runs());

    app_open("/c.c");
    CHECK(fake.programs_started == 3 && server_runs());
    stop();

    fake.programs_unknown = true;
    fake_file("/a.c", "a");
    fake_file("/b.py", "b");
    fake_file("/c.c", "c");
    app_start(mixed, 3);
    app_resize(800, 600, 2);
    CHECK(tab_count() == 3 && fake.programs_started == 0);
    fake.found_programs();
    CHECK(fake.programs_started == 1 && server_runs());
    stop();

    fake.programs_unknown = true;
    fake_file("/a.c", "a");
    fake_file("/b.py", "b");
    fake_file_bytes("/bad.txt", "\xFF\xFE", 2);
    start(NULL);
    fake.while_asking = find_programs;
    app_open_all((const char *[]){"/a.c", "/bad.txt", "/b.py"}, 3);
    CHECK(fake.questions == 1 && fake.programs_started == 1 && server_runs());
    app_open("/a.c");
    CHECK(fake.programs_started == 2 && server_runs());
    stop();
}

static void test_stopping_server(void) {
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
    fake_finish_work();
    app_stop();
    CHECK(fake.programs_started == 3 && fake.programs_stopped == 3 && !server_runs());
    fake_reset();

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

    fake_file("/a.c", "a");
    fake_file("/n.txt", "n");
    start("/a.c");
    app_open("/n.txt");
    run_action("workspace: reload");
    app_open("/a.c");
    CHECK(fake.programs_started == 1 && fake.programs_stopped == 0 && server_runs());
    run_action("workspace: reload");
    CHECK(fake.programs_started == 2 && fake.programs_stopped == 1 && server_runs());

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

// The word is at column 9 of the first line of /a.c, and `left` and `top` are where its popup begins.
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
        bool is_popup = item->text_length == 0 && item->color == theme_for(false)->panel && item->height > 20 &&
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

    check_answer("```c\\nint a\\n```\\n---\\nOne\\ntwo.\\n\\n```\\nlast\\n```", "int a\n\nOne two.\n\nlast");
    check_answer("1. a\\n2) b\\n   more\\n  * c\\n\\n# Big\\n**bold** 2 ** 3 __x__ a_b_c", "1. a\n2) b more\n  • c\n\nBig\nbold 2 ** 3 __x__ a_b_c");
    check_answer("a &lt;b&gt; &copy; [l](u) `` x ` `` `open", "a <b> &copy; [l](u) x ` `open");
    check_answer("|a|b|\\n|-|-|\\n|1|2|\\n\\n> said\\n> so", "|a|b|\n|-|-|\n|1|2|\n\n> said\n> so");
    check_answer("text\\n\\n    one\\n\\n      two\\n\\n~~~\\nnever closed", "text\n\none\n\n  two\n\nnever closed");
    check_answer("    code", "code");
    check_answer("```c\\n```\\na", "a");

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

    app_mouse_move(20, 500);
    fake_wait(2);
    CHECK(shows("last") && copies("first word\n\nl"));
    app_follow(left + 7 * cell, top + 3);
    app_mouse_up();
    CHECK(shows("last") && cursor_offset() == 0);
    app_mouse_move(20, 500);
    fake_wait(2);
    CHECK(!shows("last"));

    const SaidProblem problems[] = {{0, 8, 11, 1, "an unknown"}, {0}};
    say_problems("file:///a.c", 1, problems);
    float x;
    float y;
    point_at(9, 0, &x, &y);
    app_mouse_move(x, y);
    fake_wait(0.5);
    app_mouse_down(left + 4 * cell, top + 3, 2, false);
    CHECK(copies("unknown") && say_result("textDocument/hover", "{\"contents\":\"more\"}") && shows("more"));
    app_mouse_drag(left + 5 * cell, top + 3);
    app_mouse_up();
    CHECK(copies("unknown") && app_key(KEY_ESCAPE, 0) && !shows("more"));

    open_answer("{\"contents\":\"first word\\n\\nlast\"}", &left, &top);
    app_mouse_down(left + 3 * cell, top + 2.5f * height, 1, false);
    app_command(COMMAND_DESCRIBE);
    CHECK(say_result("textDocument/hover", "{\"contents\":\"ab\"}") && shows("ab"));
    app_mouse_drag(left + 9 * cell, top + 3);
    app_mouse_up();
    CHECK(copies("ab"));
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
            app_hold_command(random_number(&random) % 2);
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
    "{\"textDocumentSync\":2,\"hoverProvider\":true,\"definitionProvider\":true,\"documentHighlightProvider\":true,"
    "\"referencesProvider\":true,\"completionProvider\":{\"triggerCharacters\":[\".\"]}}";

static void check_server_is_needed(void) {
    bool needed = false;

    for (size_t i = 0; i < tab_count(); i++) {
        const char *path = side_of(tab_at(i))->path;
        needed |= path && strcmp(path + strlen(path) - 2, ".c") == 0;
    }

    CHECK(server_runs() == needed);
}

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
            app_hold_command(random_number(&random) % 2);
            app_mouse_move(x, y);
            app_scroll(0, y - 150);
            break;
        case 8:
            fake_answer(DONT_SAVE);

            if (random_number(&random) % 2) {
                app_follow(x, y);
            } else {
                app_mouse_down(x, random_number(&random) % 4 ? y : app.left.y / 2, 1, false);
                app_mouse_drag((float)(random_number(&random) % 400), y);
                fake_wait(random_number(&random) % 2 ? 0 : 0.1);

                if (random_number(&random) % 4 == 0) {
                    app_command((Command[]){COMMAND_CANCEL, COMMAND_NEW, COMMAND_FIRST_TAB}[random_number(&random) % 3]);
                }

                app_draw();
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
            switch (random_number(&random) % 5) {
            case 0:
                app_command(COMMAND_FIRST_TAB + random_number(&random) % 3);
                break;
            case 1:
                fake_answer(DONT_SAVE);
                app_close_tab();
                fake_forget_answers();
                app_open("/a.c");
                break;
            case 2:
                fake_answer(DONT_SAVE);
                app_open((const char *[]){"/a.c", "/b.c", "/n.txt"}[random_number(&random) % 3]);
                fake_forget_answers();
                break;
            case 3:
                app_command(COMMAND_NEW);
                break;
            case 4:
                fake_answer(DONT_SAVE);
                if (tab_count() > 1) {
                    app_close_tab();
                }
                fake_forget_answers();
                break;
            }
            if (server_runs()) {
                if (random_number(&random) % 3 == 0) {
                    char some[256];
                    char other[128];
                    random_place(&random, other, sizeof other);
                    snprintf(some, sizeof some, "[{\"uri\":\"file:///b.c\",%s},{\"uri\":\"file:///a.c\",%s}]", other, place);
                    say_result("textDocument/definition", message);
                    say_references(some, random_number(&random) % 2 ? some : "[]", random_number(&random) % 2);
                } else if (random_number(&random) % 3 == 0) {
                    char uses[256];
                    snprintf(uses, sizeof uses, "[{%s}]", place);
                    say_result("textDocument/documentHighlight", uses);
                } else {
                    say_result(random_number(&random) % 2 ? "textDocument/hover" : "textDocument/definition", message);
                }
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

typedef struct {
    uint64_t text;
    uint32_t pixels[200][1200];
} Picture;

static uint64_t fnv(uint64_t hash, const void *data, size_t length) {
    const unsigned char *bytes = data;

    for (size_t i = 0; i < length; i++) {
        hash = (hash ^ bytes[i]) * 1099511628211u;
    }

    return hash;
}

// Everything between the line numbers and the right edge, moved to where it is without scrolling.
static void take_picture(Picture *picture, const Frame *frame, const View *view, float text_left, double from,
                         double to) {
    memset(picture, 0, sizeof *picture);

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];
        double left = (double)(item->x - text_left) + view->scroll_x;
        double right = left + (double)item->width;

        // The line numbers and what hides the text under them don't move.
        if (item->x < text_left && item->x + item->width <= text_left) {
            continue;
        }

        if (item->text_length > 0) {
            if (right > from && left < to) {
                double numbers[] = {left, (double)item->y, (double)item->width};
                picture->text = fnv(picture->text, numbers, sizeof numbers);
                picture->text = fnv(picture->text, frame->text + item->text, item->text_length);
                picture->text = fnv(picture->text, &item->color, sizeof item->color);
            }

            continue;
        }

        for (int y = (int)item->y; y < (int)(item->y + item->height) && y < 200; y++) {
            for (int x = (int)(2 * (fmax(left, from) - from)); x < (int)(2 * (fmin(right, to) - from)); x++) {
                if (y >= 0) {
                    picture->pixels[y][x] = item->color;
                }
            }
        }
    }
}

static size_t near_edge(const Editor *editor, size_t line, size_t column, uint64_t *random) {
    size_t length = buffer_length(editor->buffer);
    size_t beside = column + random_number(random) % 7;
    size_t offset = walk_to_column(editor->buffer, line, beside > 3 ? beside - 3 : 0, editor->tab_width).offset;

    // Servers can also mean a place inside a character.
    offset += random_number(random) % 4 == 0;

    return offset < length ? offset : length;
}

enum { SIDEWAYS_LINES = 8, SIDEWAYS_COLUMNS = 3000 };
typedef struct {
    bool columns[SIDEWAYS_LINES + 1][SIDEWAYS_COLUMNS];
} Marked;

typedef enum { USED, UNDERLINED, SELECTED, FOUND } Mark;

// What is composed at the head looks as if it had been typed there.
typedef struct {
    const Buffer *text;
    size_t head;
    size_t length;
    int tab_width;
} Typed;

static size_t typed_column(const Typed *typed, size_t line, size_t offset, bool end) {
    Place place = walk_to_offset(typed->text, line, offset, typed->tab_width);
    char cluster[CLUSTER_LIMIT];

    if (end && place.offset < offset) {
        size_t size = walk_cluster(typed->text, place.offset, cluster);
        place.column += walk_columns(cluster, size, place.column, typed->tab_width);
    }

    return place.column;
}

// The columns that a range marks. An underline is never narrower than one column, and a selected newline takes one.
static void mark(Marked *marked, const Typed *typed, size_t start, size_t end, Mark kind) {
    const Buffer *buffer = typed->text;
    start += start >= typed->head ? typed->length : 0;
    end += end > typed->head ? typed->length : 0;
    end = end > start ? end : start;

    for (size_t line = buffer_line_at(buffer, start); line <= buffer_line_at(buffer, end); line++) {
        size_t line_start = buffer_line_start(buffer, line);
        size_t line_end = buffer_line_end(buffer, line);
        size_t first = start > line_start ? start : line_start;
        size_t last = end < line_end ? end : line_end;

        bool newline = kind == SELECTED && end > line_end;

        if (first > last || (first == last && !newline && (kind != UNDERLINED || start < line_start))) {
            continue;
        }

        size_t from = typed_column(typed, line, first, false);
        size_t to = typed_column(typed, line, last, true);
        to += newline || (kind == UNDERLINED && to == from);
        CHECK(to <= SIDEWAYS_COLUMNS);
        memset(marked->columns[line] + from, true, to - from);
    }
}

static void check_marked(const Marked *marked, const Frame *frame, const View *view, float text_left, Mark kind) {
    const Theme *theme = theme_for(false);
    uint32_t color = kind == SELECTED ? theme->selection : kind == FOUND ? theme->search_result : theme->same_name;
    static Marked drawn;
    memset(&drawn, 0, sizeof drawn);

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];

        if (kind == UNDERLINED ? item->height == 1 && item->width < 1 : item->color == color) {
            size_t line = (size_t)((item->y - VIEW_TOP) / view->font.line_height);
            size_t from = (size_t)((item->x - text_left) / view->font.cell_width);
            size_t to = (size_t)ceil((double)((item->x + item->width - text_left) / view->font.cell_width));
            memset(drawn.columns[line] + from, true, to - from);
        }
    }

    CHECK(memcmp(&drawn, marked, sizeof drawn) == 0);
}

static int by_start(const void *a, const void *b) {
    size_t x = ((const Problem *)a)->start;
    size_t y = ((const Problem *)b)->start;

    return (x > y) - (x < y);
}

static size_t count_characters(const Frame *frame) {
    size_t count = 0;

    for (size_t i = 0; i < frame->count; i++) {
        count += frame->items[i].text_length > 0;
    }

    return count;
}

// A view that is scrolled sideways has to show what one shows that is wide enough for all of the text.
static void fuzz_sideways(uint64_t seed) {
    enum { LINES = SIDEWAYS_LINES, PARTS = 90, LONGEST_PART = 26, PROBLEMS = 40, USES = 12, SHOWN = 50 };
    static const char *const parts[] = {"a", "b", "ab", " ", "plain words ", "\t", "\xC3\xA6", "\xE6\xBC\xA2",
                                        "\xF0\x9F\x98\x80", "e\xCC\x81", "\xE2\x80\x8B", "\xFF", "\xF0\x9F",
                                        "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9"};
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 21;
    char *bytes = malloc(LINES * PARTS * LONGEST_PART);
    size_t filled = 0;

    for (size_t line = 0; line < LINES; line++) {
        size_t count = random_number(&random) % PARTS;

        for (size_t i = 0; i < count; i++) {
            const char *part = parts[random_number(&random) % (sizeof parts / sizeof *parts)];
            memcpy(bytes + filled, part, strlen(part));
            filled += strlen(part);
        }

        bytes[filled++] = '\n';
    }

    Editor editor;
    editor_open(&editor, bytes, filled);
    size_t length = buffer_length(editor.buffer);
    const Theme *theme = theme_for(false);
    Frame frame = {0};

    for (int round = 0; round < 12; round++) {
        View view = {.height = 200, .scale = 2, .font = {.cell_width = 8, .line_height = 18}};
        float text_left = view_text_left(&view, &editor);
        size_t column = random_number(&random) % 4 ? random_number(&random) % 160 : 0;
        double from = (double)column * 8 + (double)(random_number(&random) % 16) / 2;
        double to = from + SHOWN * 8;
        size_t right = column + SHOWN;
        Problem problems[PROBLEMS];
        Use uses[USES];

        for (size_t i = 0; i < PROBLEMS + USES; i++) {
            size_t line = random_number(&random) % LINES;
            size_t start = near_edge(&editor, line, random_number(&random) % 2 ? column : right, &random);
            start = random_number(&random) % 8 ? start : buffer_line_start(editor.buffer, line);
            size_t sizes[] = {0, 1, 3, random_number(&random) % 60, random_number(&random) % 900};
            size_t end = start + sizes[random_number(&random) % 5];
            end = end < length ? end : length;

            if (i < PROBLEMS) {
                Severity severity = (Severity)(PROBLEM_ERROR + random_number(&random) % 4);
                problems[i] = (Problem){.start = start, .end = end, .severity = severity, .message = ""};
            } else {
                size_t line_end = buffer_line_end(editor.buffer, buffer_line_at(editor.buffer, start));
                uses[i - PROBLEMS] = (Use){.start = start, .end = end < line_end ? end : line_end};
            }
        }

        qsort(problems, PROBLEMS, sizeof *problems, by_start);
        size_t head = near_edge(&editor, random_number(&random) % LINES, column, &random);
        size_t anchor = near_edge(&editor, random_number(&random) % LINES, right, &random);
        static const char *const compositions[] = {"", "", "\xE3\x81\xAB\xE3\x81\xBB", "a longer one, with a\ttab"};
        const char *composition = compositions[random_number(&random) % 4];
        editor_select(&editor, *composition || random_number(&random) % 3 == 0 ? head : anchor, head);
        editor_compose(&editor, "", 0, 0);
        Match link = {uses[0].start, uses[0].end};
        // The last ones are parts of a character.
        static const char *const queries[] = {"", "ab", "ab", "e", "\xCC\x81", "ae"};
        const char *query = queries[random_number(&random) % 6];
        DrawOptions options = {
            .query = query,
            .query_length = strlen(query),
            .problems = problems,
            .problem_count = random_number(&random) % (PROBLEMS + 1),
            .uses = uses,
            .use_count = random_number(&random) % (USES + 1),
            .link = random_number(&random) % 2 && link.end > link.start ? &link : NULL,
        };

        view.width = text_left + 30000;
        frame_begin(&frame, 0);
        draw_editor(&frame, &view, &editor, theme, options);

        // Inside a character, what is composed is there as if the cursor were before it.
        Place cursor = walk_to_offset(editor.buffer, buffer_line_at(editor.buffer, head), head, editor.tab_width);
        size_t text_alone = count_characters(&frame);
        editor_compose(&editor, composition, strlen(composition), strlen(composition));
        frame_begin(&frame, 0);
        draw_editor(&frame, &view, &editor, theme, options);
        size_t added = strlen(composition);
        CHECK(count_characters(&frame) > text_alone || added == 0);
        Buffer *copy = buffer_copy(editor.buffer);
        buffer_replace(copy, cursor.offset, cursor.offset, composition, added);
        Typed typed = {copy, cursor.offset, added, editor.tab_width};
        static Marked marked;
        memset(&marked, 0, sizeof marked);

        for (size_t i = 0; i < options.problem_count; i++) {
            mark(&marked, &typed, problems[i].start, problems[i].end, UNDERLINED);
        }

        check_marked(&marked, &frame, &view, text_left, UNDERLINED);
        memset(&marked, 0, sizeof marked);

        for (size_t i = 0; i < options.use_count; i++) {
            mark(&marked, &typed, uses[i].start, uses[i].end, USED);
        }

        check_marked(&marked, &frame, &view, text_left, USED);
        memset(&marked, 0, sizeof marked);
        const Selection *selection = &editor.selections[0];
        mark(&marked, &typed, selection_start(selection), selection_end(selection), SELECTED);
        check_marked(&marked, &frame, &view, text_left, SELECTED);
        memset(&marked, 0, sizeof marked);
        Match match = {0};

        while (find_first(editor.buffer, query, options.query_length, match.end, length, &match)) {
            mark(&marked, &typed, match.start, match.end, FOUND);
        }

        check_marked(&marked, &frame, &view, text_left, FOUND);
        buffer_free(copy);
        static Picture wanted;
        static Picture picture;
        take_picture(&wanted, &frame, &view, text_left, from, to);
        size_t drawn = frame.count;
        view.width = text_left + SHOWN * 8;
        view.scroll_x = from;
        frame_begin(&frame, 0);
        draw_editor(&frame, &view, &editor, theme, options);
        take_picture(&picture, &frame, &view, text_left, from, to);
        CHECK(memcmp(&picture, &wanted, sizeof picture) == 0);
        CHECK(frame.count <= drawn);

        // Drawing all that is before the edge would take long. Only what is composed there can reach into the view.
        double before = *composition ? fmax(0, from - (double)cursor.column * 8) : 0;

        for (size_t i = 0; i < frame.count; i++) {
            CHECK((double)frame.items[i].x > (double)text_left - before - 100);
        }
    }

    frame_free(&frame);
    editor_close(&editor);
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 20;
    test_action_names();
    test_languages_at_start();
    test_missing_language();
    test_leftovers();
    use_languages("build/home");
    app_prepare();
    test_missing_server();
    test_waits_for_programs();
    test_servers_there();
    test_open_edit_save();
    test_schema();
    test_start_view();
    test_workspace();
    test_closing_workspace();
    test_tabs();
    test_tab_bar();
    test_dragging_tabs();
    test_file_icons();
    test_sidebar();
    test_sidebar_changes();
    test_sidebar_links();
    test_selecting_files();
    test_moving_files();
    test_moving_saved_file();
    test_copying_files();
    test_opening_early_copy();
    test_deleting_files();
    test_undoing_copies();
    test_menu();
    test_naming_files();
    test_renaming_files();
    test_dragging_files();
    test_sidebar_shortcuts();
    test_ignored();
    test_git_states();
    test_line_marks();
    test_waiting_for_git();
    test_saving_ignore_rules();
    test_watching();
    test_refreshing_in_background();
    test_quitting_during_changes();
    test_quitting_much_later();
    test_cancelled_quit();
    test_closing_during_changes();
    test_closing_behind_question();
    test_saving_during_deletion();
    test_refused_save_during_deletion();
    test_quitting_behind_failed_save();
    test_deleting_behind_question();
    test_closing_several_during_save();
    test_changes_behind_waiting_one();
    test_typing_during_deletion();
    test_renaming_during_save();
    test_changes_during_copy();
    test_changes_before_shown();
    test_own_changes_without_reading();
    test_long_sidebar();
    test_sidebar_width();
    test_zoomed_sidebar();
    test_zoom_without_file();
    test_settings();
    test_opening_settings();
    test_saving_zoom();
    test_zoom_in_open_settings();
    test_slow_zoom();
    test_canceled_save_as();
    test_missing_settings_folder();
    test_custom_themes();
    test_choosing_theme();
    test_theme_in_open_settings();
    test_theme_beside_unfinished_settings();
    test_newer_settings_in_the_tab();
    test_choice_over_a_wrong_setting();
    test_theme_that_only_the_tab_lacks();
    test_choosing_instead_of_missing_theme();
    test_beside_sidebar();
    test_opening_several();
    test_opening_many();
    test_saving_while_opening();
    test_saving_all();
    test_panel();
    test_reload();
    test_typing_during_save();
    test_failed_save_keeps_work();
    test_closing();
    test_changed_on_disk();
    test_live_file();
    test_style_of_newer_text();
    test_changes();
    test_old_lines();
    test_restoring_ends();
    test_line_endings();
    test_new_document();
    test_recovery();
    test_saving_shared();
    test_failing_shared();
    test_failing_shared_while_recovering();
    test_reloading_half_written();
    test_failing_save_as();
    test_recovery_after_save_as();
    test_recovering_tabs();
    test_encodings();
    test_find();

    for (uint64_t seed = 0; seed < 5; seed++) {
        fuzz_matches(seed);
    }

    test_hidden_characters();
    test_invisible_characters();
    test_stray_joiners();
    test_input_methods();
    test_pairs();
    test_pairs_in_code();
    test_colors_of_next_frame();
    test_installed_language();
    test_installed_language_in_changes();
    test_mouse();
    test_changing_during_drag();
    test_colors();
    test_idle();
    test_problems();
    test_problems_on_long_line();
    test_suggestions();
    test_no_suggestions_in_string();
    test_suggestions_in_header();
    test_suggested_values();
    test_suggested_snippets();
    test_suggested_line_endings();
    test_information();
    test_information_nearby();
    test_markdown();
    test_selecting_information();
    test_definition();
    test_same_file();
    test_definition_elsewhere();
    test_server_across_tabs();
    test_server_for_several();
    test_stopping_server();
    test_nowhere_to_go();
    test_uses();
    test_link();
    test_references();
    test_waiting_for_references();
    test_no_references();
    test_references_without_project();
    test_ignored_code();
    test_index_links();
    test_index_folder_links();
    test_index_linked_root();
    test_index_links_inside();
    test_folder_with_two_names();
    test_headers_behind_links();
    test_names_of_system_headers();
    test_names_in_hidden_headers();
    test_references_through_link();
    test_reading_ahead();
    test_many_references();
    test_growing_list();
    test_growing_short_list();
    test_end_of_a_list();
    test_colors_of_many_files();
    test_slow_list();
    test_colors_of_long_list();
    test_headers();

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        fuzz(seed);
        fuzz_sidebar(seed);
        fuzz_server(seed);
        fuzz_markdown(seed);

        if (seed % 4 == 0) {
            fuzz_sideways(seed);
        }
    }

    printf("app: passed, seeds %llu to %llu\n", (unsigned long long)first, (unsigned long long)(first + rounds - 1));
}
