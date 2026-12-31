#include "closing.h"

#include "app.h"
#include "editor/text/allocate.h"
#include "language/definitions.h"
#include "opening.h"
#include "recovering.h"
#include "saving.h"
#include "settings/applying.h"
#include "sidebar/changing.h"
#include "sidebar/sidebar.h"
#include "starting.h"
#include "tabs.h"
#include "workspace.h"

#include <string.h>

#define ANSWER_SECONDS 0.05

typedef enum {
    CLOSE_NOTHING,
    CLOSE_TAB,
    CLOSE_WORKSPACE,
    CLOSE_WINDOW,
} Closing;

static struct {
    size_t questions;
    bool workspace;
    char *folder; // To open instead of the workspace.
    bool window;
} waiting;

static void forget_waiting(void) {
    free(waiting.folder);
    waiting.folder = NULL;
    waiting.workspace = false;
    waiting.window = false;
}

static void wait_for(Closing what, uint64_t only, const char *folder) {
    Tab *tab = tab_with(only);

    if (what == CLOSE_TAB && tab) {
        tab->closes = true;
    } else if (what == CLOSE_WORKSPACE) {
        char *own = folder ? duplicate(folder) : NULL;
        free(waiting.folder);
        waiting.folder = own;
        waiting.workspace = true;
    } else if (what == CLOSE_WINDOW) {
        waiting.window = true;
    }
}

static bool is_about(const Tab *tab, uint64_t only) {
    return only == 0 || tab->id == only;
}

static bool any_saving(uint64_t only) {
    for (size_t i = 0; i < tab_count(); i++) {
        if (is_being_saved(tab_at(i)) && is_about(tab_at(i), only)) {
            return true;
        }
    }

    return only == 0 && is_saving_settings();
}

static bool must_wait(Closing what, uint64_t only) {
    return waiting.questions > 0 || any_saving(only) || (what == CLOSE_WORKSPACE && has_waiting_change()) ||
           (what == CLOSE_WINDOW && is_changing_files());
}

static Tab *next_modified(uint64_t only, size_t *index) {
    while (*index < tab_count()) {
        Tab *tab = tab_at((*index)++);

        if (is_about(tab, only) && is_modified(tab)) {
            return tab;
        }
    }

    return NULL;
}

static int ask(uint64_t only, size_t count) {
    const char *const buttons[3] = {count == 1 ? "Save" : "Save All", "Don’t Save", "Cancel"};
    const char **names = allocate(count * sizeof *names);
    char title[ERROR_LIMIT];
    const char *detail = "Your changes will be lost if you don’t save them.";
    size_t index = 0;

    for (size_t i = 0; i < count; i++) {
        Tab *tab = next_modified(only, &index);
        names[i] = display_name(tab);

        if (tab->half_written) {
            detail = "A save stopped in the middle, so the text from before is gone too. All of it will be lost if you "
                     "don’t save it.";
        }
    }

    if (count == 1) {
        snprintf(title, sizeof title, "Save changes to “%.150s”?", names[0]);
    } else {
        snprintf(title, sizeof title, "Save changes to %zu files?", count);
    }

    int answer = ask_about(title, names, count, detail, buttons, 3);
    free(names);

    return answer;
}

static bool save_modified(uint64_t only) {
    size_t index = 0;

    // They ask nothing, and a save that is refused below must not leave them to the deletion.
    for (Tab *tab; (tab = next_modified(only, &index));) {
        if (side_of(tab)->path && is_being_deleted(side_of(tab)->path)) {
            save_tab(tab, false);
        }
    }

    index = 0;

    for (Tab *tab; (tab = next_modified(only, &index));) {
        if (!save_tab(tab, false)) {
            return false;
        }
    }

    return true;
}

static bool settle(uint64_t only, bool *saves) {
    size_t count = 0;
    size_t index = 0;

    while (next_modified(only, &index)) {
        count++;
    }

    int answer = count > 0 ? ask(only, count) : 1;
    index = 0;

    if (answer == 1) {
        for (Tab *tab; (tab = next_modified(only, &index));) {
            tab->saved = side_of(tab)->editor.revision;
            drop_recovery(tab);
            tab->half_written = false;
        }

        update_title();
        return true;
    }

    *saves = answer == 0 && save_modified(only);

    return false;
}

static bool may_close(Closing what, uint64_t only, const char *folder) {
    if (what == CLOSE_WORKSPACE || what == CLOSE_WINDOW) {
        forget_waiting();
    }

    if (must_wait(what, only)) {
        wait_for(what, only, folder);
        return false;
    }

    bool saves = false;
    begin_question();
    bool settled = settle(only, &saves);
    end_question();

    // The system can ask to quit again while the question is open, which has the same answer.
    if (what == CLOSE_WINDOW) {
        waiting.window = false;
    }

    if (saves) {
        wait_for(what, only, folder);
        go_on_closing();
    }

    return settled;
}

static void close_now(Closing what, uint64_t only, const char *folder) {
    Tab *tab = tab_with(only);

    switch (what) {
    case CLOSE_NOTHING:
    case CLOSE_WINDOW:
        return;
    case CLOSE_TAB:
        if (tab) {
            remove_tab(tab);
        }
        return;
    case CLOSE_WORKSPACE:
        if (folder) {
            open_workspace(folder);
        } else {
            stop_workspace();
        }

        remove_all_tabs();
        restart_sidebar();
        return;
    }
}

static Tab *next_closing(void) {
    for (size_t i = 0; i < tab_count(); i++) {
        if (tab_at(i)->closes && !must_wait(CLOSE_TAB, tab_at(i)->id)) {
            return tab_at(i);
        }
    }

    return NULL;
}

void go_on_closing(void) {
    for (Tab *tab; (tab = next_closing());) {
        uint64_t id = tab->id;
        tab->closes = false;

        if (may_close(CLOSE_TAB, id, NULL)) {
            close_now(CLOSE_TAB, id, NULL);
        }
    }

    if (waiting.workspace && !must_wait(CLOSE_WORKSPACE, 0)) {
        char *folder = waiting.folder;
        waiting.folder = NULL;

        if (may_close(CLOSE_WORKSPACE, 0, folder)) {
            close_now(CLOSE_WORKSPACE, 0, folder);
        }

        free(folder);
    }

    if (waiting.window && !must_wait(CLOSE_WINDOW, 0)) {
        waiting.window = false;
        platform_quit();
    }
}

void cancel_closing(uint64_t id) {
    Tab *tab = tab_with(id);

    if (tab) {
        tab->closes = false;
    }

    forget_waiting();
}

void begin_question(void) {
    waiting.questions++;
}

static void go_on_later(void *unused) {
    (void)unused;
    go_on_closing();
}

void end_question(void) {
    waiting.questions--;
    platform_after(0, go_on_later, NULL);
}

bool wait_for_answer(void (*again)(void *context), void *context) {
    if (waiting.questions > 0) {
        platform_after(ANSWER_SECONDS, again, context);
    }

    return waiting.questions > 0;
}

void change_workspace(const char *folder) {
    if (may_close(CLOSE_WORKSPACE, 0, folder)) {
        close_now(CLOSE_WORKSPACE, 0, folder);
    }
}

void close_workspace(void) {
    if (workspace_folder() && may_close(CLOSE_WORKSPACE, 0, NULL)) {
        close_now(CLOSE_WORKSPACE, 0, NULL);
    }
}

bool may_discard(void) {
    return may_close(CLOSE_NOTHING, current_tab()->id, NULL);
}

void close_tab(Tab *tab) {
    uint64_t id = tab->id;
    forget_definition();

    if (may_close(CLOSE_TAB, id, NULL)) {
        close_now(CLOSE_TAB, id, NULL);
    }
}

bool app_close_tab(void) {
    Tab *tab = current_tab();

    if (tab) {
        close_tab(tab);
    }

    return tab;
}

// If this returns true, Swan ends, so what the user gave up is thrown away in here and never before.
bool app_may_close(void) {
    save_settings();
    forget_definition();

    return may_close(CLOSE_WINDOW, 0, NULL);
}

void stop_closing(void) {
    free(waiting.folder);
    memset(&waiting, 0, sizeof waiting);
}
