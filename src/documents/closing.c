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

typedef enum {
    CLOSE_NOTHING,
    CLOSE_TAB,
    CLOSE_WORKSPACE,
    CLOSE_WINDOW,
} Closing;

static struct {
    Closing waiting; // Never CLOSE_WINDOW.
    uint64_t tab;    // 0 for all.
    char *folder;
    bool quits;
    bool asking;
    bool failed;
    size_t holds;
} closing;

static void forget_waiting(void) {
    free(closing.folder);
    closing.folder = NULL;
    closing.waiting = CLOSE_NOTHING;
    closing.quits = false;
}

static void wait_for(Closing what, uint64_t tab, const char *folder) {
    if (what == CLOSE_WINDOW) {
        closing.quits = true;
    } else if (what > closing.waiting || (what == closing.waiting && what != CLOSE_NOTHING)) {
        char *own = folder ? duplicate(folder) : NULL;
        free(closing.folder);
        closing.waiting = what;
        closing.tab = tab;
        closing.folder = own;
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

    return only == 0 && is_saving_zoom();
}

static bool must_wait(Closing what, uint64_t only) {
    return closing.holds > 0 || any_saving(only) || (what == CLOSE_WORKSPACE && has_waiting_change()) ||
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

    *saves = answer == 0;
    closing.failed = false;

    for (Tab *tab; *saves && (tab = next_modified(only, &index));) {
        *saves = save_tab(tab, false) && !closing.failed;
    }

    return false;
}

static bool may_close(Closing what, uint64_t only, const char *folder) {
    // The system can ask for more while a question is open.
    if (closing.asking) {
        return false;
    }

    if (what == CLOSE_WORKSPACE || what == CLOSE_WINDOW) {
        forget_waiting();
    }

    if (must_wait(what, only)) {
        wait_for(what, only, folder);
        return false;
    }

    bool saves = false;
    closing.asking = true;
    hold_closing();
    bool settled = settle(only, &saves);
    release_closing();
    closing.asking = false;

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

void go_on_closing(void) {
    if (closing.waiting != CLOSE_NOTHING && !must_wait(closing.waiting, closing.tab)) {
        Closing what = closing.waiting;
        uint64_t only = closing.tab;
        char *folder = closing.folder;
        closing.waiting = CLOSE_NOTHING;
        closing.folder = NULL;

        if (may_close(what, only, folder)) {
            close_now(what, only, folder);
        }

        free(folder);
    }

    if (closing.quits && !must_wait(CLOSE_WINDOW, 0)) {
        closing.quits = false;
        platform_quit();
    }
}

void cancel_closing(void) {
    closing.failed = true;
    forget_waiting();
}

void hold_closing(void) {
    closing.holds++;
}

static void go_on_later(void *unused) {
    (void)unused;
    go_on_closing();
}

void release_closing(void) {
    closing.holds--;
    platform_after(0, go_on_later, NULL);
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
    save_zoom();
    forget_definition();

    return may_close(CLOSE_WINDOW, 0, NULL);
}

void stop_closing(void) {
    free(closing.folder);
    memset(&closing, 0, sizeof closing);
}
