#include "applying.h"

#include "app.h"
#include "documents/opening.h"
#include "documents/recovering.h"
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
    FileStamp stamp;
    Settings working; // The last ones without a problem.
    bool unsaved;     // The size of the text isn't in the file yet.
    double zoomed;
    bool waiting;
} own;

static void report(const char *problem) {
    show_failure(FILE_NAME, problem);
}

static void folder_changed(void *context, const char *path) {
    check_settings();
}

static void save_when_quiet(void *unused) {
    (void)unused;
    double left = own.zoomed + SAVE_SECONDS - platform_time();
    own.waiting = own.unsaved && left > 0;

    if (own.waiting) {
        platform_after(left, save_when_quiet, NULL);
    } else {
        save_zoom();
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

void check_settings(void) {
    if (!own.path) {
        return;
    }

    // The folder may not have been there before.
    own.watch = own.watch ? own.watch : platform_watch(own.folder, folder_changed, NULL);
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

void start_settings(void) {
    own.working = settings_default();
    own.folder = platform_config_folder();

    if (own.folder) {
        size_t size = strlen(own.folder) + sizeof "/" FILE_NAME;
        own.path = allocate(size);
        snprintf(own.path, size, "%s/" FILE_NAME, own.folder);
    }

    check_settings();
}

static bool write_file(char *bytes, size_t length, bool byte_order_mark, FileStamp *stamp, char error[ERROR_LIMIT]) {
    // If this fails, writing says why.
    platform_make_folder(own.folder);
    Buffer *text = buffer_new(bytes, length);
    SaveJob *job = save_job_new(own.path, text, byte_order_mark, 0);
    save_job_run(job);
    bool succeeded = job->succeeded;
    *stamp = job->stamp;
    snprintf(error, ERROR_LIMIT, "%s", job->error);
    save_job_free(job);
    buffer_free(text);

    return succeeded;
}

void open_settings(void) {
    if (!own.path) {
        return;
    }

    if (!tab_of(own.path) && !exists(platform_stamp(own.path))) {
        char *text = settings_template();
        FileStamp stamp;
        char error[ERROR_LIMIT];

        if (!write_file(text, strlen(text), false, &stamp, error)) {
            tell_unopened(own.path, error);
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

    if (settings_edit(text, length, SETTING_FONT_SIZE, (double)app.font_size, &edit) && edit.text[0]) {
        editor_checkpoint(editor, EDIT_OTHER, edit.start);
        editor_change(editor, edit.start, edit.end, edit.text, strlen(edit.text));
    }

    free(text);
    tab->saved = modified ? tab->saved : editor->revision;

    if (tab == current_tab()) {
        refresh(before);
    } else if (editor->revision != before) {
        syntax_update(side->syntax, editor->buffer);

        if (modified) {
            schedule_recovery();
        }
    }
}

void save_zoom(void) {
    // A size that somebody wrote into the file since then wins.
    check_settings();

    if (!own.unsaved || !own.path) {
        return;
    }

    Tab *tab = tab_of(own.path);

    if (tab && tab->save) {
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

    // Swan tries again once the file is right.
    if (!settings_edit(file.bytes, file.length, SETTING_FONT_SIZE, (double)app.font_size, &edit)) {
        free(file.bytes);
        return;
    }

    if (!edit.text[0]) {
        free(file.bytes);
        own.unsaved = false;
        return;
    }

    size_t length;
    char *edited = settings_edited(file.bytes, file.length, &edit, &length);
    FileStamp stamp;
    free(file.bytes);

    if (!write_file(edited, length, file.byte_order_mark, &stamp, error)) {
        char problem[ERROR_LIMIT];
        snprintf(problem, sizeof problem, "Couldn’t save the size of the text. %.200s", error);
        report(problem);
        return;
    }

    own.unsaved = false;
    own.working.values[SETTING_FONT_SIZE] = (double)app.font_size;

    if (tab && exists(file.stamp) && same_stamp(side_of(tab)->stamp, file.stamp)) {
        change_tab(tab, stamp);
    }

    check_settings();
}

void stop_settings(void) {
    platform_unwatch(own.watch);
    free(own.folder);
    free(own.path);
    memset(&own, 0, sizeof own);
}
