#include "saving.h"

#include "closing.h"
#include "language/definitions.h"
#include "opening.h"
#include "recovering.h"
#include "settings/applying.h"
#include "sidebar/changing.h"
#include "sidebar/sidebar.h"
#include "starting.h"
#include "workspace.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Tab *tab_saved_by(const SaveJob *job) {
    for (size_t i = 0; i < tab_count(); i++) {
        if (tab_at(i)->save == job) {
            return tab_at(i);
        }
    }

    return NULL;
}

void go_on_saving(Tab *tab) {
    bool again = tab->save_again;
    bool choose_path = tab->save_again_as;
    tab->save = NULL;
    tab->save_again = false;
    tab->save_again_as = false;
    uint64_t id = tab->id;

    if (again && !save_tab(tab, choose_path)) {
        cancel_closing(id);
    }

    go_on_closing();
}

static void save_done(void *context) {
    if (wait_for_answer(save_done, context)) {
        return;
    }

    SaveJob *job = context;
    Tab *tab = tab_saved_by(job);
    bool succeeded = job->succeeded;
    bool half_written = !succeeded && exists(job->stamp);

    if (!tab) {
        save_job_free(job);
        go_on_closing();
        return;
    }

    if (job->copy && !half_written) {
        drop_copy(job->copy);
    }

    if (succeeded) {
        tab->saved = job->revision;
        side_of(tab)->stamp = job->stamp;

        if (tab->half_written) {
            tab->half_written = false;
            outdate_recovery(tab);
        }

        if (tab == current_tab()) {
            server_saved(app.server);
            update_title();
        }

        if (is_modified(tab)) {
            schedule_recovery();
        } else {
            drop_recovery(tab);
        }

        refresh_sidebar();
        check_settings();
    } else {
        tab->save = NULL;
        tab->save_again = false;
        tab->save_again_as = false;
        char detail[2 * ERROR_LIMIT];
        snprintf(detail, sizeof detail, "%s", job->error);

        if (half_written) {
            // No text of the tab is the one that the file has, not even that from before.
            tab->saved = 0;
            tab->half_written = true;
            side_of(tab)->stamp = job->stamp;
            snprintf(detail, sizeof detail, "%s Only a part of the file was written.", job->error);
            recover_from_copy(tab, job->copy);
            update_title();
        }

        schedule_recovery();
        char title[ERROR_LIMIT];
        snprintf(title, sizeof title, "Couldn’t save “%.150s”", display_name(tab));
        // What is asked for while the message is open still counts.
        cancel_closing(tab->id);
        tell(title, detail);
    }

    save_job_free(job);

    if (succeeded) {
        go_on_saving(tab);
    }
}

static bool choose_path_for(uint64_t id) {
    Tab *tab = tab_with(id);
    show_tab(tab);
    forget_definition();
    begin_question();
    char *path = app.left.path ? platform_choose_save(NULL, display_name(tab))
                               : platform_choose_save(workspace_folder(), "Untitled.txt");
    end_question();
    tab = tab_with(id);

    // Anything can happen while the dialog is open, such as another program opening a folder.
    if (!path || !tab) {
        free(path);
        return false;
    }

    Tab *other = tab_of(path);

    if (other && other != tab) {
        char title[ERROR_LIMIT];
        snprintf(title, sizeof title, "“%.150s” is open in another tab", name_of(path));
        tell(title, "Close that tab first, or choose another name.");
        free(path);
        return false;
    }

    show_tab(tab);
    free(app.left.path);
    app.left.path = path;
    open_language();
    // The dialog has already asked about replacing the file.
    app.left.stamp = platform_stamp(path);
    tab->saved = 0;
    outdate_recovery(tab);
    schedule_recovery();
    update_title();

    return true;
}

static bool may_overwrite(Tab *tab) {
    const Side *side = side_of(tab);
    FileStamp now = platform_stamp(side->path);

    if (!exists(now) || same_stamp(now, side->stamp)) {
        return true;
    }

    static const char *const buttons[] = {"Overwrite", "Cancel"};
    const char *detail = tab->half_written ? "A save stopped in the middle, or another program changed it. Saving replaces "
                                             "what it has now."
                                           : "Another program changed it. Saving replaces those changes.";
    char title[ERROR_LIMIT];
    snprintf(title, sizeof title, "“%.150s” changed on disk", display_name(tab));

    return ask_about(title, NULL, 0, detail, buttons, 2) == 0;
}

bool save_tab(Tab *tab, bool choose_path) {
    if (tab->save) {
        tab->save_again = true;
        tab->save_again_as |= choose_path;
        return true;
    }

    uint64_t id = tab->id;

    if ((!side_of(tab)->path || choose_path) && !choose_path_for(id)) {
        return false;
    }

    tab = tab_with(id);
    tab->save_waits = is_being_deleted(side_of(tab)->path);

    // Otherwise the deletion would take what was saved. The last thing that the user asked for has to win.
    if (tab->save_waits) {
        tab->saved = 0;
        schedule_recovery();
        update_title();
        return true;
    }

    if (wait_for_settings(tab_with(id))) {
        return true;
    }

    if (!may_overwrite(tab_with(id)) || !(tab = tab_with(id))) {
        return false;
    }

    // The write of the settings may have begun while the question was open.
    if (wait_for_settings(tab)) {
        return true;
    }

    complete_settings(tab);
    const Side *side = side_of(tab);
    tab->save = save_job_new(side->path, side->editor.buffer, tab->byte_order_mark, side->editor.revision);
    tab->save->copy = platform_stamp(side->path).shared ? copy_for_save(tab) : NULL;
    platform_background(save_job_run, save_done, tab->save);

    return true;
}

void save_waiting_tabs(void) {
    for (size_t i = 0; i < tab_count(); i++) {
        uint64_t id = tab_at(i)->id;

        if (tab_at(i)->save_waits && !save_tab(tab_at(i), false)) {
            cancel_closing(id);
        }
    }
}
