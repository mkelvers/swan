#include "applying.h"

#include "app.h"
#include "documents/closing.h"
#include "documents/opening.h"
#include "documents/recovering.h"
#include "documents/saving.h"
#include "documents/starting.h"
#include "documents/tabs.h"
#include "editor/text/allocate.h"
#include "language/information.h"
#include "language/linking.h"
#include "language/suggesting.h"
#include "notice.h"
#include "settings.h"
#include "typing.h"

#include <math.h>
#include <string.h>

#define FILE_NAME "settings.toml"
// Long enough to hold the keys without a write for every step.
#define SAVE_SECONDS 0.5

static struct {
    char *folder; // NULL if there is no place for it.
    char *path;
    PlatformWatch *watch;
    // The folder that has the file itself if the one in ours is a link, or NULL.
    char *linked;
    PlatformWatch *linked_watch;
    FileStamp stamp;
    Settings working; // The last ones without a problem.
    bool unsaved;     // The size of the text isn't in the file yet.
    double zoomed;
    bool waiting;
    SaveJob *writing; // NULL unless the size is on its way to the file.
    FileStamp replaced;
    double written;
    bool opens; // As soon as it is written.
} own;

static void report(const char *problem) {
    show_failure(FILE_NAME, problem);
}

static void folder_changed(void *context, const char *path) {
    check_settings();
}

static void save_size(bool now);

static void save_when_quiet(void *unused) {
    (void)unused;
    double left = own.zoomed + SAVE_SECONDS - platform_time();
    own.waiting = own.unsaved && left > 0;

    if (own.waiting) {
        platform_after(left, save_when_quiet, NULL);
    } else {
        save_size(false);
    }
}

static void save_soon(void) {
    own.unsaved = true;
    own.zoomed = platform_time();

    if (!own.waiting) {
        own.waiting = true;
        platform_after(SAVE_SECONDS, save_when_quiet, NULL);
    }
}

static void apply(Settings settings) {
    Settings before = own.working;
    own.working = settings;

    if ((float)settings.values[SETTING_FONT_SIZE] != (float)before.values[SETTING_FONT_SIZE]) {
        own.unsaved = false;
        close_suggestions();
        close_popup();
        leave_link();
        set_font_size((float)settings.values[SETTING_FONT_SIZE]);
        platform_redraw();
    } else if (own.unsaved) {
        // The file may have been wrong when the text was zoomed.
        save_soon();
    }

    if (settings.values[SETTING_THEME] != before.values[SETTING_THEME]) {
        platform_appearance((Appearance)settings.values[SETTING_THEME]);
    }
}

static void read_settings(void) {
    // Swan's own write isn't news. The file is read when it is done.
    if (own.writing) {
        return;
    }

    FileStamp now = platform_stamp(own.path);

    if (same_stamp(now, own.stamp)) {
        return;
    }

    own.stamp = now;
    hide_failures(FILE_NAME);
    Settings settings = settings_default();

    if (exists(now)) {
        LoadedFile file;
        char error[ERROR_LIMIT];

        if (!document_load(own.path, &file, error)) {
            // Fits no file, so that the next check tries again.
            own.stamp = (FileStamp){.file = -1};
            report(error);
            return;
        }

        own.stamp = file.stamp;
        bool right = settings_read(file.bytes, file.length, &settings, report);
        free(file.bytes);

        if (!right) {
            return;
        }
    }

    apply(settings);
}

static void linked_changed(void *context, const char *path) {
    // It may be a large project, where only this folder matters. A watch can't end itself, so the link isn't followed.
    if (strcmp(path, own.linked) == 0) {
        read_settings();
    }
}

static void follow_linked_file(void) {
    char *folder = platform_resolve(own.folder);
    char *file = platform_resolve(own.path);
    char *slash = file ? strrchr(file, '/') : NULL;

    if (slash) {
        slash[slash == file] = 0;
    }

    char *linked = folder && slash && strcmp(folder, file) != 0 ? file : NULL;
    bool same = linked && own.linked ? strcmp(linked, own.linked) == 0 : linked == own.linked;

    if (!same || (linked && !own.linked_watch)) {
        platform_unwatch(own.linked_watch);
        free(own.linked);
        own.linked = linked ? duplicate(linked) : NULL;
        own.linked_watch = linked ? platform_watch(linked, linked_changed, NULL) : NULL;
    }

    free(folder);
    free(file);
}

void check_settings(void) {
    if (own.path) {
        // Watching begins first, so that no change is missed.
        own.watch = own.watch ? own.watch : platform_watch(own.folder, folder_changed, NULL);
        follow_linked_file();
        read_settings();
    }
}

void start_settings(void) {
    own.working = settings_default();
    own.folder = platform_config_folder();

    if (own.folder) {
        size_t size = strlen(own.folder) + sizeof "/" FILE_NAME;
        own.path = allocate(size);
        snprintf(own.path, size, "%s/" FILE_NAME, own.folder);
        // A folder that isn't there can't be watched.
        platform_make_folder(own.folder);
    }

    check_settings();
}

static SaveJob *job_for(char *bytes, size_t length, bool byte_order_mark) {
    Buffer *text = buffer_new(bytes, length);
    SaveJob *job = save_job_new(own.path, text, byte_order_mark, 0);
    buffer_free(text);
    // If this fails, the write says why.
    platform_make_folder(own.folder);

    return job;
}

void open_settings(void) {
    if (!own.path) {
        return;
    }

    if (own.writing) {
        own.opens = true;
        return;
    }

    if (!tab_of(own.path) && !exists(platform_stamp(own.path))) {
        char *text = settings_template();
        SaveJob *job = job_for(text, strlen(text), false);
        save_job_run(job);
        bool succeeded = job->succeeded;

        if (!succeeded) {
            tell_unopened(own.path, job->error);
        }

        save_job_free(job);

        if (!succeeded) {
            return;
        }
    }

    check_settings();
    app_open(own.path);
}

void zoom_to(float size) {
    // Two decimals, so that the file has the same size as the window.
    set_font_size(roundf(size * 100) / 100);
    save_soon();
}

// Makes the same change in an open tab, so that saving it later doesn't take the change back.
static void change_tab(Tab *tab, FileStamp stamp) {
    Side *side = side_of(tab);
    Editor *editor = &side->editor;
    size_t length = buffer_length(editor->buffer);
    char *text = allocate(length);
    buffer_read(editor->buffer, 0, length, text);
    bool modified = is_modified(tab);
    uint64_t before = editor->revision;
    SettingEdit edit;
    side->stamp = stamp;

    if (settings_edit(text, length, SETTING_FONT_SIZE, own.written, &edit) && edit.text[0]) {
        editor_checkpoint(editor, EDIT_OTHER, edit.start);
        editor_change(editor, edit.start, edit.end, edit.text, strlen(edit.text));
    }

    free(text);
    // With unsaved changes, no revision has what is in the file now.
    tab->saved = modified ? 0 : editor->revision;

    if (tab == current_tab()) {
        refresh(before);
        update_title();
    } else if (editor->revision != before) {
        syntax_update(side->syntax, editor->buffer);

        if (modified) {
            schedule_recovery();
        }
    }
}

static void size_written(void *context) {
    SaveJob *job = context;

    // Swan may have stopped.
    if (own.writing != job) {
        save_job_free(job);
        return;
    }

    Tab *tab = tab_of(own.path);
    bool waits = tab && tab->save == job;
    bool opens = own.opens;
    own.writing = NULL;
    own.opens = false;

    if (job->succeeded) {
        own.working.values[SETTING_FONT_SIZE] = own.written;

        if (tab && exists(own.replaced) && same_stamp(side_of(tab)->stamp, own.replaced)) {
            change_tab(tab, job->stamp);
        }
    } else {
        own.unsaved = true;
    }

    check_settings();

    if (!job->succeeded) {
        char problem[ERROR_LIMIT];
        snprintf(problem, sizeof problem, "Couldn’t save the size of the text. %.200s", job->error);
        report(problem);
    }

    save_job_free(job);

    if (opens) {
        open_settings();
    }

    if (waits) {
        go_on_saving(tab);
    } else {
        after_saving(true);
    }
}

static void save_size(bool now) {
    // A size that somebody wrote into the file since then wins.
    check_settings();

    if (!own.unsaved || !own.path) {
        return;
    }

    Tab *tab = tab_of(own.path);

    if (own.writing || (tab && tab->save)) {
        save_soon();
        return;
    }

    LoadedFile file = {0};
    char error[ERROR_LIMIT];

    if (!exists(platform_stamp(own.path))) {
        file.bytes = settings_template();
        file.length = strlen(file.bytes);
    } else if (!document_load(own.path, &file, error)) {
        report(error);
        return;
    }

    SettingEdit edit;
    bool possible = settings_edit(file.bytes, file.length, SETTING_FONT_SIZE, (double)app.font_size, &edit);

    // If it isn't possible, Swan tries again once the file is right.
    if (!possible || !edit.text[0]) {
        free(file.bytes);
        own.unsaved = !possible;
        return;
    }

    size_t length;
    char *edited = settings_edited(file.bytes, file.length, &edit, &length);
    free(file.bytes);
    own.unsaved = false;
    own.replaced = file.stamp;
    own.written = (double)app.font_size;
    own.writing = job_for(edited, length, file.byte_order_mark);

    if (now) {
        save_job_run(own.writing);
        size_written(own.writing);
    } else {
        platform_background(save_job_run, size_written, own.writing);
    }
}

void save_zoom(void) {
    save_size(true);
}

bool is_saving_zoom(void) {
    return own.writing;
}

bool wait_for_zoom(Tab *tab) {
    if (!own.writing || tab_of(own.path) != tab) {
        return false;
    }

    tab->save = own.writing;
    tab->save_again = true;

    return true;
}

void stop_settings(void) {
    platform_unwatch(own.watch);
    platform_unwatch(own.linked_watch);
    free(own.folder);
    free(own.path);
    free(own.linked);
    memset(&own, 0, sizeof own);
}
