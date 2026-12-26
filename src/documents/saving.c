#include "saving.h"

#include "app.h"
#include "document.h"
#include "language/definitions.h"
#include "opening.h"
#include "recovering.h"
#include "sides.h"
#include "workspace.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    uint64_t revision;
    bool byte_order_mark;
    bool running;
    bool again;
    bool again_as;
    bool then_quit;
} saves;

bool is_modified(void) {
    return app.left.editor.revision != saves.revision;
}

void set_saved(bool byte_order_mark) {
    saves.byte_order_mark = byte_order_mark;
    saves.revision = app.left.editor.revision;
}

void set_unsaved(void) {
    saves.revision = 0;
}

bool has_byte_order_mark(void) {
    return saves.byte_order_mark;
}

bool is_saving(void) {
    return saves.running;
}

static const char *display_name(void) {
    return app.left.path ? name_of(app.left.path) : "Untitled";
}

static void save_done(void *context) {
    SaveJob *job = context;
    saves.running = false;

    if (job->succeeded) {
        saves.revision = job->revision;
        app.left.stamp = job->stamp;
        server_saved(app.server);
        platform_title(app.left.path, is_modified());

        if (!is_modified()) {
            drop_recovery();
        }
    } else {
        char title[ERROR_LIMIT];
        snprintf(title, sizeof title, "Couldn’t save “%s”", display_name());
        tell(title, job->error);
        saves.then_quit = false;
        saves.again = false;
        saves.again_as = false;
    }

    save_job_free(job);

    if (saves.again) {
        bool choose_path = saves.again_as;
        saves.again = false;
        saves.again_as = false;
        save_document(choose_path);
    } else if (saves.then_quit) {
        saves.then_quit = false;
        platform_quit();
    }
}

void save_document(bool choose_path) {
    if (saves.running) {
        saves.again = true;
        saves.again_as |= choose_path;
        return;
    }

    if (!app.left.path || choose_path) {
        char *path = app.left.path ? platform_choose_save(NULL, display_name())
                                   : platform_choose_save(workspace_folder(), "Untitled.txt");

        if (!path) {
            saves.then_quit = false;
            return;
        }

        // The save panel has already asked about replacing an existing file.
        forget_visits(true);
        free(app.left.path);
        app.left.path = path;
        open_language();
        app.left.stamp = platform_stamp(path);
    }

    FileStamp now = platform_stamp(app.left.path);

    if (exists(now) && !same_stamp(now, app.left.stamp)) {
        static const char *const buttons[] = {"Overwrite", "Cancel"};
        char title[ERROR_LIMIT];
        snprintf(title, sizeof title, "“%s” changed on disk", display_name());

        if (platform_ask(title, "Another program changed it. Saving replaces those changes.", buttons, 2) != 0) {
            saves.then_quit = false;
            return;
        }
    }

    saves.running = true;
    SaveJob *job = save_job_new(app.left.path, app.left.editor.buffer, saves.byte_order_mark, app.left.editor.revision);
    platform_background(save_job_run, save_done, job);
}

bool may_discard(bool quitting) {
    // While a save runs the text on disk isn't final, so wait for it.
    if (saves.running) {
        saves.then_quit = quitting;
        return false;
    }

    if (!is_modified()) {
        return true;
    }

    static const char *const buttons[] = {"Save", "Don’t Save", "Cancel"};
    char title[ERROR_LIMIT];
    snprintf(title, sizeof title, "Save changes to “%s”?", display_name());
    int answer = platform_ask(title, "Your changes will be lost if you don’t save them.", buttons, 3);

    if (answer == 0) {
        saves.then_quit = quitting;
        save_document(false);
        return false;
    }

    if (answer != 1) {
        return false;
    }

    saves.revision = app.left.editor.revision;
    drop_recovery();

    return true;
}

bool app_may_close(void) {
    return may_discard(true);
}

void stop_saving(void) {
    memset(&saves, 0, sizeof saves);
}
