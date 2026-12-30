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

enum { DONT_SAVE = 1, GIVEN_UP_LIMIT = 1024, SEEN_LIMIT = 64 };

typedef struct {
    uint64_t tab; // 0 for the text of a file.
    char *text;
    bool older;
} Text;

typedef enum { NOT_ASKED, MAY_HAPPEN, MUST_HAPPEN } Request;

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
    bool ended;
} losing;

static const char *const names[] = {"one.txt", "two.txt", "three.txt", "f", "f/four.txt", "f/five.txt", "six.txt"};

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

    if (losing.depth == 0 && pick(3) == 0) {
        go_on_behind_question();
    }

    // Something may have been saved to them behind the question.
    if (replaces && answer == 0) {
        give_up_files(title, detail);
    }

    bool failed = strncmp(title, "Couldn’t save", strlen("Couldn’t save")) == 0 || strstr(title, "is open in another tab");

    if (count == 1 ? failed : answer == count - 1) {
        may_be_off();
    }

    for (size_t i = 0; i < asked_count; i++) {
        Tab *tab = tab_with(asked[i]);

        if (tab && is_closing(title) && answer == DONT_SAVE) {
            CHECK(losing.discarded_count < SEEN_LIMIT);
            losing.discarded[losing.discarded_count++] = tab->id;
        } else if (tab && is_deleting(title) && answer == 0) {
            char *text = text_of_tab(tab);
            give_up(tab->id, text);
            free(text);
        }
    }

    return answer;
}

// A file can move to the path of one that was opened while it was being deleted.
static bool has_newer_tab(Tab *tab) {
    for (size_t i = 0; i < tab_count(); i++) {
        if (tab_at(i) != tab && strcmp(side_of(tab_at(i))->path, side_of(tab)->path) == 0) {
            return true;
        }
    }

    return false;
}

static void check_nothing_lost(void) {
    for (size_t i = 0; i < losing.seen_count; i++) {
        const Text *seen = &losing.seen[i];
        CHECK(tab_with(seen->tab) || seen->older || is_discarded(seen->tab) || is_given_up(seen->tab, seen->text) || on_disk(seen->text));
    }

    forget_seen();

    for (size_t i = 0; i < tab_count(); i++) {
        Tab *tab = tab_at(i);
        char *text = text_of_tab(tab);
        CHECK(is_modified(tab) || is_given_up(tab->id, text) || on_disk(text) || has_newer_tab(tab));
        CHECK(losing.seen_count < SEEN_LIMIT);
        losing.seen[losing.seen_count++] = (Text){tab->id, text, has_newer_tab(tab)};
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
        CHECK(is_discarded(tab->id) || is_given_up(tab->id, text) || on_disk(text) || has_newer_tab(tab));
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
    snprintf(path, 256, "%s/%s", workspace_folder() ? workspace_folder() : "/w", names[pick(7)]);
}

static void go_to_tab(Tab *tab) {
    leave_rows();
    show_tab(tab);
}

static void save_some(bool as) {
    char path[256];
    Tab *tab = tab_at(pick(tab_count()));
    go_to_tab(tab);
    random_path(path);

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
    random_path(path);
    random_path(other);
    char *paths[] = {path, other};
    size_t count = strcmp(path, other) != 0 && !strstr(path, "/f") && !strstr(other, "/f") && is_file(other) ? 1 + pick(2) : 1;

    if (!workspace_folder() || (!is_file(path))) {
        return;
    }

    switch (pick(5)) {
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
    default:
        if (pick(2)) {
            undo_change();
        } else {
            redo_change();
        }
        break;
    }
}

static void act(void) {
    char path[256];

    switch (pick(18)) {
    case 0:
    case 1:
    case 2:
        if (tab_count() > 0) {
            char word[24];
            snprintf(word, sizeof word, "w%u ", losing.words++);
            go_to_tab(tab_at(pick(tab_count())));
            app_text(word, strlen(word), NO_REPLACEMENT, NO_REPLACEMENT);
            see_newer(current_tab());
        }
        break;
    case 3:
    case 4:
        random_path(path);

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

    for (size_t i = 0; i < 7; i++) {
        if (strcmp(names[i], "f") != 0) {
            char path[64];
            char text[64];
            snprintf(path, sizeof path, "/w/%s", names[i]);
            snprintf(text, sizeof text, "%s in w", names[i]);
            fake_file(path, text);
            snprintf(path, sizeof path, "/v/%s", names[i]);
            snprintf(text, sizeof text, "%s in v", names[i]);
            fake_file(path, text);
        }
    }

    app_start((const char *[]){"/w"}, 1);
    app_resize(800, 600, 2);
    fake.may_quit = quit_for_good;
    fake.answers = answer_randomly;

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
    fake_finish_work();
    app_stop();
    fake_finish_begun();
    fake_reset();
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 20;
    use_languages("build/home");
    app_prepare();

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        try_at_random(seed);
    }

    printf("closing: passed, seeds %llu to %llu\n", (unsigned long long)first, (unsigned long long)(first + rounds - 1));
}
