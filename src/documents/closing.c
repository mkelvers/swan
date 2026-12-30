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

#define CHANGING_SECONDS 0.1

typedef enum {
    CLOSE_NOTHING,
    CLOSE_TAB,
    CLOSE_WORKSPACE,
    CLOSE_WINDOW,
} Closing;

static struct {
    Closing waiting;
    uint64_t tab;    // 0 for all.
    char *folder;
    bool asking;
    bool failed;
    bool quits_after_changes;
} closing;

static void wait_for(Closing what, uint64_t tab, const char *folder) {
    char *own = folder ? duplicate(folder) : NULL;
    free(closing.folder);
    closing.waiting = what;
    closing.tab = tab;
    closing.folder = own;
}

static bool is_about(const Tab *tab, uint64_t only) {
    return only == 0 || tab->id == only;
}

static bool any_saving(uint64_t only) {
    for (size_t i = 0; i < tab_count(); i++) {
        if (tab_at(i)->save && is_about(tab_at(i), only)) {
            return true;
        }
    }

    return only == 0 && is_saving_zoom();
}

static bool must_wait(Closing what, uint64_t only) {
    return any_saving(only) || (what == CLOSE_WORKSPACE && has_waiting_change());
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

    // While a file is being saved, the text on the disk isn't final.
    if (must_wait(what, only)) {
        wait_for(what, only, folder);
        return false;
    }

    wait_for(CLOSE_NOTHING, 0, NULL);
    closing.quits_after_changes &= what != CLOSE_WINDOW;
    bool saves = false;
    closing.asking = true;
    bool settled = settle(only, &saves);
    closing.asking = false;

    if (saves && what != CLOSE_NOTHING) {
        wait_for(what, only, folder);

        if (!must_wait(what, only)) {
            after_saving(true);
        }
    }

    return settled;
}

static void close_now(Closing what, uint64_t only, const char *folder) {
    Tab *tab = tab_with(only);

    switch (what) {
    case CLOSE_NOTHING:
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
    case CLOSE_WINDOW:
        platform_quit();
        return;
    }
}

void after_saving(bool succeeded) {
    if (!succeeded) {
        closing.failed = true;
        wait_for(CLOSE_NOTHING, 0, NULL);
        return;
    }

    if (closing.waiting == CLOSE_NOTHING || closing.asking || must_wait(closing.waiting, closing.tab)) {
        return;
    }

    Closing what = closing.waiting;
    uint64_t only = closing.tab;
    char *folder = closing.folder;
    closing.folder = NULL;

    // More may have been typed while the file was being saved.
    if (may_close(what, only, folder)) {
        close_now(what, only, folder);
    }

    free(folder);
}

void change_workspace(const char *folder) {
    closing.quits_after_changes = false;

    if (may_close(CLOSE_WORKSPACE, 0, folder)) {
        close_now(CLOSE_WORKSPACE, 0, folder);
    }
}

void close_workspace(void) {
    closing.quits_after_changes = false;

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

static void quit_after_changes(void *context) {
    if (closing.quits_after_changes && !closing.asking && !is_changing_files()) {
        closing.quits_after_changes = false;
        platform_quit();
    } else if (closing.quits_after_changes) {
        platform_after(CHANGING_SECONDS, quit_after_changes, NULL);
    }
}

bool app_may_close(void) {
    save_zoom();
    forget_definition();

    if (is_changing_files()) {
        closing.quits_after_changes = true;
        platform_after(CHANGING_SECONDS, quit_after_changes, NULL);
        return false;
    }

    return may_close(CLOSE_WINDOW, 0, NULL);
}

void stop_closing(void) {
    free(closing.folder);
    memset(&closing, 0, sizeof closing);
}
