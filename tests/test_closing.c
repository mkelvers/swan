#include "examples.h"

#include "app.h"
#include "documents/closing.h"
#include "documents/opening.h"
#include "documents/tabs.h"
#include "fake_platform.h"
#include "sidebar/changing.h"
#include "sidebar/sidebar.h"
#include "sides.h"
#include "workspace.h"

enum { SAVE = 0, DONT_SAVE = 1, GIVEN_UP_LIMIT = 1024, SEEN_LIMIT = 64 };

typedef struct {
    uint64_t tab; // 0 for the text of a file.
    char *text;
} Text;

typedef enum { NOT_ASKED, MAY_HAPPEN, MUST_HAPPEN } Request;

static void begin(const char *folder) {
    app_start(&folder, 1);
    app_resize(800, 600, 2);
}

static void end(void) {
    fake_finish_work();
    app_stop();
    fake_finish_begun();
    fake_reset();
}

static void type(const char *text) {
    app_text(text, strlen(text), NO_REPLACEMENT, NO_REPLACEMENT);
}

static bool on_disk_in_project(const char *text) {
    for (size_t i = 0; i < FILE_LIMIT; i++) {
        const char *path = fake_path(i);

        if (path && strncmp(path, "/project/", 9) == 0 && strcmp(fake_contents(path), text) == 0) {
            return true;
        }
    }

    return false;
}

static void move_finished_copy(void) {
    change_name("/project/f/a.txt", "/project/c.txt");
    change_name("/project/g/a.txt", "/project/f/a.txt");
}

static void bring_back(void) {
    fake_file("/project/t.txt", "theirs");
}

static void test_moving_into_deletion(void) {
    fake_file("/project/f/a.txt", "a");
    fake_file("/project/b.txt", "b");
    begin("/project");
    fake.busy = true;
    fake_answer(0);
    delete_files((char *[]){"/project/f"}, 1);
    move_files((char *[]){"/project/b.txt"}, 1, "/project/f");
    CHECK(fake_contents("/project/b.txt"));
    fake.busy = false;
    fake_wait(1);
    CHECK(fake_contents("/project/b.txt") && !fake_contents("/project/f/a.txt"));
    CHECK(strstr(fake.last_question, "Couldn’t move “b.txt”"));
    end();
}

static void check_moving_before_second_deletion(char *first, char *second, const char *from, const char *moved) {
    fake_file("/project/f/a.txt", "a");
    fake_file("/project/g/a.txt", "b");
    begin("/project");
    fake.busy = true;
    fake_answer(0);
    fake_answer(0);
    delete_files(&first, 1);
    delete_files(&second, 1);
    fake.busy = false;
    fake.newest_first = true;

    while (fake_contents("/project/f/a.txt") && fake_finish_one()) {
    }

    fake.busy = true;
    change_name(from, second);
    fake.busy = false;
    fake_wait(1);
    CHECK(fake_contents(moved) && strcmp(fake_contents(moved), "b") == 0);
    end();
}

static void test_moving_before_second_deletion(void) {
    char file[] = "/project/f/a.txt";
    char folder[] = "/project/f";
    check_moving_before_second_deletion(file, file, "/project/g/a.txt", file);
    check_moving_before_second_deletion(file, folder, "/project/g", file);
}

static void test_deleting_copied(void) {
    char *const folder[] = {"/project/f"};

    for (int i = 0; i < 2; i++) {
        fake_file("/project/f/a.txt", "a");
        fake_folder_link("/project/link", "/project/f");
        begin("/project");
        fake.busy = true;

        if (i == 0) {
            duplicate_files(folder, 1);
        } else {
            copy_files((char *[]){"/project/link/a.txt"}, 1, "/project");
        }

        fake.newest_first = true;
        fake_answer(0);
        delete_files(folder, 1);
        fake.busy = false;
        fake_wait(1);
        const char *copy = fake_contents(i == 0 ? "/project/f copy/a.txt" : "/project/a.txt");
        CHECK(copy && strcmp(copy, "a") == 0 && !fake_contents("/project/f/a.txt"));
        end();
    }
}

static void test_deleting_folder_copied_into(void) {
    fake_file("/project/f/a.txt", "a");
    fake_file("/project/b.txt", "b");
    begin("/project");
    fake.busy = true;
    copy_files((char *[]){"/project/b.txt"}, 1, "/project/f");
    fake.newest_first = true;
    fake_answer(0);
    int questions = fake.questions;
    delete_files((char *[]){"/project/f"}, 1);
    CHECK(fake.questions == questions);
    fake.busy = false;
    fake_wait(1);
    CHECK(strstr(fake.last_question, "delete “f”") && fake.questions == questions + 1);
    CHECK(!fake_contents("/project/f/a.txt") && !fake_contents("/project/f/b.txt") && fake_contents("/project/b.txt"));
    end();
}

static void test_several_waiting(void) {
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    fake_file("/project/c.txt", "c");
    fake_file("/project/d.txt", "d");
    begin("/project");
    fake.busy = true;
    fake_answer(0);
    delete_files((char *[]){"/project/a.txt", "/project/b.txt"}, 2);
    change_name("/project/c.txt", "/project/a.txt");
    change_name("/project/d.txt", "/project/b.txt");
    CHECK(fake_contents("/project/c.txt") && fake_contents("/project/d.txt"));
    fake.busy = false;
    fake_wait(1);
    CHECK(strcmp(fake_contents("/project/a.txt"), "c") == 0 && fake_contents("/project/b.txt"));
    CHECK(strcmp(fake_contents("/project/b.txt"), "d") == 0);
    end();
}

static void test_copying_into_deletion(void) {
    fake_file("/project/f/a.txt", "a");
    fake_file("/project/b.txt", "b");
    begin("/project");
    fake.busy = true;
    fake_answer(0);
    delete_files((char *[]){"/project/f"}, 1);
    fake.newest_first = true;
    copy_files((char *[]){"/project/b.txt"}, 1, "/project/f");
    fake.busy = false;
    fake_wait(1);
    CHECK(fake_contents("/project/b.txt") && !fake_contents("/project/f/a.txt"));
    CHECK(fake_contents("/project/f/b.txt") || strstr(fake.last_question, "Couldn’t copy “b.txt”"));
    end();
}

static void test_moving_onto_saved_file(void) {
    fake_file("/project/f/a.txt", "a");
    fake_file("/project/g/a.txt", "precious");
    begin("/project");
    app_open("/project/f/a.txt");
    fake.busy = true;
    fake_answer(0);
    delete_files((char *[]){"/project/f"}, 1);
    type("my ");
    fake.busy = false;
    fake_wait(1);
    CHECK(tab_count() == 1 && !fake_contents("/project/f/a.txt"));
    fake.busy = true;
    app_command(COMMAND_SAVE);
    change_name("/project/g", "/project/f");
    fake.busy = false;
    fake_wait(1);
    CHECK(strcmp(fake_contents("/project/g/a.txt"), "precious") == 0 && is_modified(current_tab()));
    CHECK(strstr(fake.last_detail, "open in another tab"));
    end();
}

static void test_moving_onto_file_saved_through_link(void) {
    fake_file("/project/f/a.txt", "a");
    fake_file("/project/f/b.txt", "b");
    fake_file("/project/g/a.txt", "precious");
    fake_folder_link("/project/link", "/project/f");
    begin("/project");
    app_open("/project/link/a.txt");
    fake.busy = true;
    fake_answer(0);
    delete_files((char *[]){"/project/f/a.txt"}, 1);
    type("my ");
    fake.busy = false;
    fake_wait(1);
    CHECK(tab_count() == 1 && !fake_contents("/project/f/a.txt"));
    fake.busy = true;
    app_command(COMMAND_SAVE);
    change_name("/project/g/a.txt", "/project/f/a.txt");
    fake.busy = false;
    fake_wait(1);
    CHECK(strcmp(fake_contents("/project/f/a.txt"), "my a") == 0);
    CHECK(fake_contents("/project/g/a.txt") && strcmp(fake_contents("/project/g/a.txt"), "precious") == 0);
    end();
}

static void test_copying_text_before_waiting_move(void) {
    char *const cut[] = {"/project/f"};
    fake_file("/project/f/a.txt", "a");
    fake_file("/project/g/b.txt", "b");
    begin("/project");
    fake.busy = true;
    duplicate_files(cut, 1);
    platform_copy_files((const char *const *)cut, 1, true);
    paste_files("/project/g");
    platform_copy("kept", 4);
    fake.busy = false;
    fake_wait(1);
    CHECK(fake_contents("/project/g/f/a.txt") && strcmp(fake.clipboard, "kept") == 0 && fake.clipboard_length == 4);
    end();
}

static void test_moving_beside_tab_without_file(void) {
    fake_file("/project/f/a.txt", "a");
    fake_file("/project/g/z.txt", "z");
    fake_file("/project/h/a.txt", "theirs");
    begin("/project");
    app_open("/project/f/a.txt");
    platform_delete("/project/f/a.txt");
    platform_delete("/project/f/");
    CHECK(!change_name("/project/h", "/project/f") && fake_contents("/project/h/a.txt"));
    CHECK(strstr(fake.last_detail, "open in another tab"));
    CHECK(change_name("/project/g", "/project/f") && fake_contents("/project/f/z.txt") && tab_count() == 1);
    end();
}

static void test_moving_onto_name_in_other_case(void) {
    fake.ignores_case = true;
    fake_file("/project/Note.txt", "note");
    fake_file("/project/b.txt", "b");
    begin("/project");
    app_open("/project/Note.txt");
    type("my ");
    app_open("/project/b.txt");
    platform_delete("/project/Note.txt");
    CHECK(!change_name("/project/b.txt", "/project/note.txt"));
    CHECK(strstr(fake.last_detail, "open in another tab"));
    CHECK(strcmp(app.left.path, "/project/b.txt") == 0 && strcmp(fake_contents("/project/b.txt"), "b") == 0);

    CHECK(change_name("/project/b.txt", "/project/B.txt") && strcmp(app.left.path, "/project/B.txt") == 0);
    end();
}

static void test_moving_finished_copy(void) {
    char *const copied_files[] = {"/project/a.txt", "/project/b.txt"};
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    fake_file("/project/f/k.txt", "k");
    fake_file("/project/g/a.txt", "own");
    begin("/project");
    fake_wait(1);
    fake.before_shown = move_finished_copy;
    copy_files(copied_files, 2, "/project/f");
    fake_wait(1);
    CHECK(!fake.before_shown);
    undo_change();
    CHECK(on_disk_in_project("own"));
    end();
}

static void test_coming_back_during_move(void) {
    char *const moved[] = {"/project/a.txt", "/project/b.txt"};
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    fake_file("/project/t.txt", "t");
    fake_file("/project/f/k.txt", "k");
    begin("/project");
    app_open("/project/t.txt");
    platform_delete("/project/t.txt");
    fake.while_renaming = bring_back;
    move_files(moved, 2, "/project/f");
    CHECK(!fake.while_renaming && fake_contents("/project/f/a.txt") && fake_contents("/project/f/b.txt"));
    end();
}

static void test_moving_link_onto_tab(void) {
    static const char *const opened[] = {"/project/note.txt", "/project/alias/note.txt"};

    for (int i = 0; i < 2; i++) {
        fake.ignores_case = true;
        fake_file("/project/note.txt", "note");
        fake_file("/project/d/real.txt", "real");
        fake_folder_link("/project/alias", "/project");
        fake_link("/project/link.txt", "/project/d/real.txt");
        begin("/project");
        app_open(opened[i]);
        platform_delete("/project/note.txt");
        CHECK(!change_name("/project/link.txt", "/project/Note.txt") && platform_is_link("/project/link.txt"));
        CHECK(strstr(fake.last_detail, "open in another tab"));
        end();
    }
}

static void test_renaming_during_large_copy(void) {
    char *const paths[] = {"/project/a.txt", "/project/b.txt"};
    fake_file("/project/a.txt", "a");
    fake_file("/project/b.txt", "b");
    fake_file("/project/f/k.txt", "k");
    begin("/project");
    fake.busy = true;
    copy_files(paths, 2, "/project/f");
    change_name("/project/a.txt", "/project/c.txt");
    int resolved = fake.resolved;
    fake_wait(5);
    CHECK(fake.resolved == resolved && fake_contents("/project/a.txt"));
    fake.busy = false;
    fake_wait(1);
    CHECK(fake_contents("/project/c.txt") && !fake_contents("/project/a.txt") && fake_contents("/project/f/a.txt"));
    end();
}

static void test_duplicating_in_deletion(void) {
    char *const folder[] = {"/project/f"};
    fake_file("/project/f/a.txt", "a");
    begin("/project");
    fake.busy = true;
    fake.newest_first = true;
    fake_answer(0);
    delete_files(folder, 1);
    duplicate_files((char *[]){"/project/f/a.txt"}, 1);
    fake.busy = false;
    fake_wait(1);
    CHECK(strstr(fake.last_question, "Couldn’t copy “a.txt”"));
    end();
}

static void test_saving_as_missing_file_of_tab(void) {
    static const char *const names[] = {"/project/f/note.txt", "/project/link/Note.txt"};

    for (int i = 0; i < 2; i++) {
        fake.ignores_case = true;
        fake_file("/project/f/Note.txt", "note");
        fake_file("/project/f/b.txt", "b");
        fake_folder_link("/project/link", "/project/f");
        begin("/project");
        app_open("/project/f/Note.txt");
        type("my ");
        app_open("/project/f/b.txt");
        platform_delete("/project/f/Note.txt");
        fake_choose(names[i]);
        app_command(COMMAND_SAVE_AS);
        fake_wait(1);
        CHECK(strstr(fake.last_question, "is open in another tab") && !fake_contents("/project/f/Note.txt"));
        CHECK(strcmp(app.left.path, "/project/f/b.txt") == 0);
        end();
    }
}

static void test_moving_onto_deletion_in_other_case(void) {
    char *const deleted[] = {"/project/One.txt"};
    fake.ignores_case = true;
    fake_file("/project/One.txt", "one");
    fake_file("/project/two.txt", "two");
    begin("/project");
    fake.busy = true;
    fake_answer(0);
    delete_files(deleted, 1);
    platform_delete("/project/One.txt");
    change_name("/project/two.txt", "/project/one.txt");
    fake.busy = false;
    fake_wait(1);
    CHECK(fake_contents("/project/one.txt") && strcmp(fake_contents("/project/one.txt"), "two") == 0);
    end();
}

static void test_moving_tab_onto_tab_without_files(void) {
    fake_file("/project/f/a.txt", "a");
    fake_file("/project/g/a.txt", "b");
    fake_file("/project/g/z.txt", "z");
    begin("/project");
    app_open("/project/f/a.txt");
    app_open("/project/g/a.txt");
    platform_delete("/project/f/a.txt");
    platform_delete("/project/f/");
    platform_delete("/project/g/a.txt");
    CHECK(!change_name("/project/g", "/project/f") && fake_contents("/project/g/z.txt"));
    CHECK(strcmp(app.left.path, "/project/g/a.txt") == 0);
    end();
}

static void test_deleting_beside_copy(void) {
    fake_file("/project/f/b.txt", "old");
    fake_file("/project/b.txt", "b");
    begin("/project");
    fake.busy = true;
    copy_files((char *[]){"/project/b.txt"}, 1, "/project/f");
    fake_answer(0);
    int questions = fake.questions;
    delete_files((char *[]){"/project/f/b.txt"}, 1);
    CHECK(fake.questions == questions + 1);
    fake.busy = false;
    fake_wait(1);
    CHECK(!fake_contents("/project/f/b.txt") && strcmp(fake_contents("/project/f/b copy.txt"), "b") == 0);
    end();
}

static struct {
    uint64_t random;
    unsigned words;
    Text seen[SEEN_LIMIT]; // At the end of the last step.
    size_t seen_count;
    Text given_up[GIVEN_UP_LIMIT];
    size_t given_up_count;
    uint64_t discarded[SEEN_LIMIT]; // Only counts if they close in the same step.
    size_t discarded_count;
    Request quit;
    Request other_workspace;
    const char *wanted;
    bool chooses_later; // Nothing may be chosen by then, which cancels everything.
    int depth;
    bool copied_text;
    bool ended;
} losing;

static const char *const names[] = {"one.txt", "two.txt", "three.txt", "six.txt", "f/four.txt", "f/five.txt", "f", "g/seven.txt", "g",
                                    "f/one.txt", "One.txt"};

enum { NAMES = sizeof names / sizeof *names };

// Empty for a folder, and for a name that is free at the start.
static void original_text(size_t index, char text[64]) {
    const char *name = names[index % NAMES];
    bool file = strstr(name, ".txt") && strcmp(name, "f/one.txt") != 0 && strcmp(name, "One.txt") != 0;
    snprintf(text, 64, file ? "%s in %c" : "", name, index < NAMES ? 'w' : 'v');
}

static size_t pick(size_t count) {
    return (size_t)(random_number(&losing.random) % count);
}

static char *text_of_tab(Tab *tab) {
    const Buffer *buffer = side_of(tab)->editor.buffer;
    size_t length = buffer_length(buffer);
    char *text = calloc(length + 1, 1);
    buffer_read(buffer, 0, length, text);

    return text;
}

static bool on_disk(const char *text) {
    for (size_t i = 0; i < FILE_LIMIT; i++) {
        const char *path = fake_path(i);

        if (path && strncmp(path, "/recovery/", 10) != 0 && strcmp(fake_contents(path), text) == 0) {
            return true;
        }
    }

    return false;
}

static void give_up(uint64_t tab, const char *text) {
    CHECK(losing.given_up_count < GIVEN_UP_LIMIT);
    losing.given_up[losing.given_up_count++] = (Text){.tab = tab, .text = strdup(text)};
}

static bool is_given_up(uint64_t tab, const char *text) {
    for (size_t i = 0; i < losing.given_up_count; i++) {
        const Text *given_up = &losing.given_up[i];

        if ((given_up->tab == tab || given_up->tab == 0) && strcmp(given_up->text, text) == 0) {
            return true;
        }
    }

    return false;
}

static void want_back(uint64_t tab) {
    for (size_t i = 0; i < losing.given_up_count;) {
        if (losing.given_up[i].tab == tab) {
            free(losing.given_up[i].text);
            losing.given_up[i] = losing.given_up[--losing.given_up_count];
        } else {
            i++;
        }
    }
}

static bool is_discarded(uint64_t tab) {
    for (size_t i = 0; i < losing.discarded_count; i++) {
        if (losing.discarded[i] == tab) {
            return true;
        }
    }

    return false;
}

static void forget_seen(void) {
    for (size_t i = 0; i < losing.seen_count; i++) {
        free(losing.seen[i].text);
    }

    losing.seen_count = 0;
    losing.discarded_count = 0;
}

static void see_newer(Tab *tab) {
    for (size_t i = 0; i < losing.seen_count; i++) {
        if (losing.seen[i].tab == tab->id) {
            free(losing.seen[i].text);
            losing.seen[i].text = text_of_tab(tab);
        }
    }
}

static bool mentions(const char *title, const char *detail, const char *name, size_t length) {
    char quoted[128];
    char listed[128];
    snprintf(quoted, sizeof quoted, "“%.*s”", (int)length, name);
    snprintf(listed, sizeof listed, "\n%.*s\n", (int)length, name);

    if (fake.ignores_case) {
        return strcasestr(title, quoted) || strcasestr(detail, listed) || strncasecmp(detail, listed + 1, length + 1) == 0;
    }

    return strstr(title, quoted) || strstr(detail, listed) || strncmp(detail, listed + 1, length + 1) == 0;
}

static bool is_about_path(const char *title, const char *detail, const char *path) {
    for (const char *name = path; *name;) {
        name += *name == '/';
        size_t length = strcspn(name, "/");

        if (mentions(title, detail, name, length)) {
            return true;
        }

        name += length;
    }

    return false;
}

static void may_be_off(void) {
    losing.quit = losing.quit ? MAY_HAPPEN : NOT_ASKED;
    losing.other_workspace = losing.other_workspace ? MAY_HAPPEN : NOT_ASKED;
}

static void go_on_behind_question(void) {
    // The user can't do anything else until it is answered.
    fake.before_shown = NULL;
    losing.depth++;

    switch (pick(5)) {
    case 0:
        may_be_off();
        losing.quit = MAY_HAPPEN;
        fake.quit |= app_may_close();
        break;
    case 1:
        may_be_off();
        losing.other_workspace = MAY_HAPPEN;
        app_open(pick(2) ? "/w" : "/v");
        break;
    default: {
        bool busy = fake.busy;
        fake.busy = false;
        fake_wait(0.2);
        fake.busy = busy;
        break;
    }
    }

    CHECK(!fake.quit);
    losing.depth--;
}

static void go_on_behind_panel(void) {
    if (losing.depth == 0 && pick(3) == 0) {
        go_on_behind_question();
    }
}

static bool is_closing(const char *title) {
    return strncmp(title, "Save changes to ", strlen("Save changes to ")) == 0;
}

static bool is_deleting(const char *title) {
    return strncmp(title, "Are you sure you want to ", strlen("Are you sure you want to ")) == 0;
}

static void give_up_files(const char *title, const char *detail) {
    for (size_t i = 0; i < FILE_LIMIT; i++) {
        const char *path = fake_path(i);

        if (path && strncmp(path, "/recovery/", 10) != 0 && is_about_path(title, detail, path)) {
            give_up(0, fake_contents(path));
        }
    }
}

static int answer_randomly(const char *title, const char *detail, int count) {
    uint64_t asked[SEEN_LIMIT];
    size_t asked_count = 0;

    for (size_t i = 0; i < tab_count(); i++) {
        Tab *tab = tab_at(i);
        const char *name = display_name(tab);
        bool closes = is_closing(title) && is_modified(tab) && mentions(title, detail, name, strlen(name));

        if (closes || (is_deleting(title) && is_about_path(title, detail, side_of(tab)->path))) {
            asked[asked_count++] = tab->id;
        }
    }

    int answer = count == 1 ? 0 : (int)pick((size_t)count);
    bool replaces = is_deleting(title) || strstr(title, "” changed on disk");

    if (replaces && answer == 0) {
        give_up_files(title, detail);
    }

    if (strncmp(title, "Couldn’t save", strlen("Couldn’t save")) == 0) {
        may_be_off();
    }

    if (losing.depth == 0 && pick(3) == 0) {
        go_on_behind_question();
    }

    // Something may have been saved to them behind the question.
    if (replaces && answer == 0) {
        give_up_files(title, detail);
    }

    if (count == 1 ? strstr(title, "is open in another tab") != NULL : answer == count - 1) {
        may_be_off();
    }

    for (size_t i = 0; i < asked_count; i++) {
        Tab *tab = tab_with(asked[i]);

        if (tab && is_closing(title) && answer == DONT_SAVE) {
            CHECK(losing.discarded_count < SEEN_LIMIT);
            losing.discarded[losing.discarded_count++] = tab->id;
        } else if (is_closing(title) && answer == SAVE) {
            want_back(asked[i]);
        } else if (tab && is_deleting(title) && answer == 0) {
            char *text = text_of_tab(tab);
            give_up(tab->id, text);
            free(text);
        }
    }

    return answer;
}

static bool is_only_one_at(const Tab *tab, const char *path) {
    for (size_t i = 0; i < tab_count(); i++) {
        const char *other = side_of(tab_at(i))->path;

        if (tab_at(i) != tab && (fake.ignores_case ? strcasecmp(other, path) : strcmp(other, path)) == 0) {
            return false;
        }
    }

    return true;
}

// Typing only adds in front of it, so each file ends with the text that it had at the start.
static void check_files(void) {
    for (size_t i = 0; i < 2 * NAMES; i++) {
        char text[64];
        original_text(i, text);
        bool found = !*text;

        for (size_t j = 0; j < FILE_LIMIT && !found; j++) {
            const char *path = fake_path(j);
            found = path && strncmp(path, "/recovery/", 10) != 0 && strstr(fake_contents(path), text);
        }

        for (size_t j = 0; j < losing.given_up_count && !found; j++) {
            found = losing.given_up[j].tab == 0 && strstr(losing.given_up[j].text, text);
        }

        CHECK(found);
    }
}

static void check_nothing_lost(void) {
    check_files();
    CHECK(!losing.copied_text || strcmp(fake.clipboard, "kept") == 0);
    CHECK(!losing.copied_text || fake.clipboard_length == 4);

    for (size_t i = 0; i < losing.seen_count; i++) {
        const Text *seen = &losing.seen[i];
        CHECK(tab_with(seen->tab) || is_discarded(seen->tab) || is_given_up(seen->tab, seen->text) || on_disk(seen->text));
    }

    forget_seen();

    for (size_t i = 0; i < tab_count(); i++) {
        Tab *tab = tab_at(i);
        CHECK(is_only_one_at(tab, side_of(tab)->path));
        char *text = text_of_tab(tab);
        CHECK(is_modified(tab) || is_given_up(tab->id, text) || on_disk(text));
        CHECK(losing.seen_count < SEEN_LIMIT);
        losing.seen[losing.seen_count++] = (Text){tab->id, text};
    }
}

static bool quit_for_good(void) {
    if (!app_may_close()) {
        return false;
    }

    CHECK(!is_changing_files() && losing.quit != NOT_ASKED);

    for (size_t i = 0; i < tab_count(); i++) {
        Tab *tab = tab_at(i);
        char *text = text_of_tab(tab);
        CHECK(!is_being_saved(tab));
        CHECK(is_discarded(tab->id) || is_given_up(tab->id, text) || on_disk(text));
        free(text);
    }

    int questions = fake.questions;
    CHECK(app_may_close() && fake.questions == questions);
    losing.ended = true;

    return true;
}

static bool is_file(const char *path) {
    return fake_contents(path) && !platform_is_folder(path);
}

static void random_path(char path[256]) {
    snprintf(path, 256, "%s/%s", workspace_folder() ? workspace_folder() : "/w", names[pick(NAMES)]);
}

// The sidebar and the panels give a file the name that it has on the disk.
static void random_path_on_disk(char path[256]) {
    random_path(path);

    for (size_t i = 0; fake.ignores_case && i < FILE_LIMIT; i++) {
        if (fake_path(i) && strcasecmp(fake_path(i), path) == 0) {
            snprintf(path, 256, "%s", fake_path(i));
        }
    }
}

static void go_to_tab(Tab *tab) {
    leave_rows();
    show_tab(tab);
}

static void save_some(bool as) {
    char path[256];
    Tab *tab = tab_at(pick(tab_count()));
    go_to_tab(tab);
    random_path_on_disk(path);

    // By then, another tab can have saved to any of the usual paths, which the panel would ask about.
    if (as && is_being_saved(tab)) {
        losing.chooses_later = true;
        snprintf(path, sizeof path, "/w/new %u.txt", losing.words++);
    }

    if (as && !platform_is_folder(path)) {
        // The choice can be made much later.
        static char chosen[256];
        snprintf(chosen, sizeof chosen, "%s", path);
        fake_choose(chosen);

        // The panel asks before it replaces a file.
        if (is_file(chosen)) {
            give_up(0, fake_contents(chosen));
        }
    }

    uint64_t id = current_tab()->id;
    app_command(as ? COMMAND_SAVE_AS : COMMAND_SAVE);

    // The last thing that the user asked for has to win.
    if (tab_with(id) && is_being_saved(tab_with(id))) {
        want_back(id);
    }

    if (as) {
        may_be_off();
    }
}

static void act_on_files(void) {
    char path[256];
    char other[256];
    random_path_on_disk(path);
    random_path(other);
    char *paths[] = {path, other};
    size_t count = strcasecmp(path, other) != 0 && !strstr(path, "/f") && !strstr(other, "/f") && is_file(other) ? 1 + pick(2) : 1;

    if (!workspace_folder() || !exists(platform_stamp(path))) {
        return;
    }

    switch (pick(7)) {
    case 0:
    case 1:
        delete_files(paths, count);
        break;
    case 2:
        duplicate_files(paths, count);
        break;
    case 3:
        change_name(path, other);
        break;
    case 4:
        platform_copy_files((const char *const *)paths, 1, true);
        losing.copied_text = false;
        paste_files(platform_is_folder(other) ? other : workspace_folder());
        break;
    case 5:
        platform_copy("kept", 4);
        losing.copied_text = true;
        break;
    default:
        if (pick(2)) {
            undo_change();
        } else {
            redo_change();
        }
        break;
    }
}

// Another program does it.
static void take_file_away(void) {
    char path[256];
    char aside[64];
    random_path_on_disk(path);

    if (is_file(path)) {
        snprintf(aside, sizeof aside, "/aside/%u", losing.words++);
        fake_file(aside, fake_contents(path));
        platform_delete(path);
    }
}

static void act(void) {
    char path[256];

    switch (pick(20)) {
    case 0:
    case 1:
    case 2:
        if (tab_count() > 0) {
            char word[24];
            snprintf(word, sizeof word, "w%u ", losing.words++);
            go_to_tab(tab_at(pick(tab_count())));
            type(word);
            see_newer(current_tab());
        }
        break;
    case 3:
    case 4:
        random_path_on_disk(path);

        if (is_file(path)) {
            app_open(path);
        }
        break;
    case 5:
    case 6:
        if (tab_count() > 0) {
            save_some(false);
        }
        break;
    case 7:
        if (tab_count() > 0) {
            save_some(true);
        }
        break;
    case 8:
        if (tab_count() > 0) {
            close_tab(tab_at(pick(tab_count())));
        }
        break;
    case 9:
        if (pick(2)) {
            const char *wanted = pick(3) == 0 ? NULL : pick(2) ? "/w" : "/v";

            if (!wanted && !workspace_folder()) {
                break;
            }

            losing.wanted = wanted;
            losing.quit = losing.quit ? MAY_HAPPEN : NOT_ASKED;
            losing.other_workspace = MUST_HAPPEN;

            if (wanted) {
                app_open(wanted);
            } else {
                close_workspace();
            }
        }
        break;
    case 10:
        if (pick(2)) {
            may_be_off();
            losing.quit = MUST_HAPPEN;
            platform_quit();
        }
        break;
    case 11:
        fake.busy = pick(3) > 0;
        break;
    case 12:
        fake_wait(0.3);
        break;
    case 13:
        fake.busy = false;
        fake_finish_one();
        fake.busy = pick(3) > 0;
        break;
    case 14:
        fake.writes_fail = pick(4) == 0;
        fake.changes_fail = pick(8) == 0;
        fake.newest_first = pick(2);
        break;
    case 15:
        take_file_away();
        break;
    default:
        act_on_files();
        break;
    }
}

static void act_before_shown(void) {
    losing.depth++;
    act();
    losing.depth--;
}

static const char *workspace_or_none(void) {
    return workspace_folder() ? workspace_folder() : "";
}

static void check_at_rest(void) {
    fake.busy = false;
    fake.writes_fail = false;
    fake.changes_fail = false;
    fake.before_shown = NULL;
    fake_wait(30);

    if (losing.ended) {
        return;
    }

    CHECK((losing.quit != MUST_HAPPEN || losing.chooses_later) && !is_changing_files());
    CHECK(losing.other_workspace != MUST_HAPPEN || losing.chooses_later || strcmp(workspace_or_none(), losing.wanted ? losing.wanted : "") == 0);
    check_nothing_lost();
    losing.quit = NOT_ASKED;
    losing.other_workspace = NOT_ASKED;
    losing.chooses_later = false;

    for (size_t i = 0; i < tab_count(); i++) {
        Tab *tab = tab_at(i);
        char *text = text_of_tab(tab);
        CHECK(!is_being_saved(tab));
        CHECK(!is_modified(tab) || (tab->recovery_on_disk && strstr(fake_contents(tab->recovery_path), text)));
        free(text);
    }

    // Something that was forgotten would only happen now.
    char folder[256];
    size_t tabs = tab_count();
    int questions = fake.questions;
    snprintf(folder, sizeof folder, "%s", workspace_or_none());
    fake_file("/elsewhere.txt", "elsewhere");
    duplicate_files((char *[]){"/elsewhere.txt"}, 1);
    fake_wait(1);
    undo_change();
    fake_wait(1);
    CHECK(tab_count() == tabs && fake.questions == questions && strcmp(folder, workspace_or_none()) == 0 && !fake.quit);
}

static void try_at_random(uint64_t seed) {
    memset(&losing, 0, sizeof losing);
    losing.random = seed * 0x9E3779B97F4A7C15u + 13;

    for (size_t i = 0; i < 2 * NAMES; i++) {
        char path[64];
        char text[64];
        original_text(i, text);

        if (*text) {
            snprintf(path, sizeof path, "%s/%s", i < NAMES ? "/w" : "/v", names[i % NAMES]);
            fake_file(path, text);
        }
    }

    fake.ignores_case = seed % 2;
    begin("/w");
    fake.may_quit = quit_for_good;
    fake.answers = answer_randomly;
    fake.while_choosing = go_on_behind_panel;

    for (int step = 1; step <= 150 && !losing.ended; step++) {
        if (pick(6) == 0) {
            fake.before_shown = act_before_shown;
        }

        act();

        if (!losing.ended) {
            check_nothing_lost();
        }

        if (step % 25 == 0 && !losing.ended) {
            check_at_rest();
        }
    }

    forget_seen();

    while (losing.given_up_count > 0) {
        free(losing.given_up[--losing.given_up_count].text);
    }

    fake.busy = false;
    fake.before_shown = NULL;
    fake.may_quit = NULL;
    end();
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 20;
    use_languages("build/home");
    app_prepare();
    test_moving_into_deletion();
    test_moving_onto_saved_file();
    test_moving_onto_file_saved_through_link();
    test_deleting_copied();
    test_deleting_folder_copied_into();
    test_several_waiting();
    test_copying_text_before_waiting_move();
    test_moving_beside_tab_without_file();
    test_moving_onto_name_in_other_case();
    test_moving_finished_copy();
    test_coming_back_during_move();
    test_moving_link_onto_tab();
    test_renaming_during_large_copy();
    test_duplicating_in_deletion();
    test_saving_as_missing_file_of_tab();
    test_moving_onto_deletion_in_other_case();
    test_moving_tab_onto_tab_without_files();
    test_deleting_beside_copy();
    test_copying_into_deletion();
    test_moving_before_second_deletion();

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        try_at_random(seed);
    }

    printf("closing: passed, seeds %llu to %llu\n", (unsigned long long)first, (unsigned long long)(first + rounds - 1));
}
