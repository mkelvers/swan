#include "applying.h"

#include "app.h"
#include "documents/closing.h"
#include "documents/opening.h"
#include "documents/recovering.h"
#include "documents/saving.h"
#include "documents/starting.h"
#include "documents/tabs.h"
#include "editor/text/allocate.h"
#include "notice.h"
#include "settings.h"
#include "theming.h"
#include "typing.h"

#include <math.h>
#include <string.h>

#define FILE_NAME "settings.toml"
// A shorter time would write the file for every step while the keys are held.
#define SAVE_SECONDS 0.5

static struct {
    char *folder;
    char *path;
    PlatformWatch *watch;
    // NULL unless the file in our folder is a link. Then this is the folder of the file itself.
    char *linked;
    PlatformWatch *linked_watch;
    FileStamp stamp;
    Settings working;
    // What the user sees, which is ahead of the file until it is saved.
    Settings shown;
    bool unsaved[SETTING_COUNT];
    double changed;
    bool waiting;
    SaveJob *writing;
    FileStamp replaced;
    Settings written;
    bool writes[SETTING_COUNT];
    char replaced_values[SETTING_COUNT][SETTING_VALUE_LIMIT];
    // What the text of this tab couldn't take yet. Saving the tab would remove it from the file.
    bool lacking[SETTING_COUNT];
    // What the file had before the choices that the tab lacks.
    char outdated[SETTING_COUNT][SETTING_VALUE_LIMIT];
    uint64_t lacking_tab;
    bool open_when_written;
} own;

static void report(const char *problem) {
    show_failure(FILE_NAME, problem);
}

static void folder_changed(void *context, const char *path) {
    check_settings();
}

static void save(bool now);

static bool any(const bool list[SETTING_COUNT]) {
    for (SettingId id = 0; id < SETTING_COUNT; id++) {
        if (list[id]) {
            return true;
        }
    }

    return false;
}

static void save_when_quiet(void *unused) {
    (void)unused;
    double left = own.changed + SAVE_SECONDS - platform_time();
    own.waiting = any(own.unsaved) && left > 0;

    if (own.waiting) {
        platform_after(left, save_when_quiet, NULL);
    } else {
        save(false);
    }
}

static void save_soon(void) {
    own.changed = platform_time();

    if (!own.waiting) {
        own.waiting = true;
        platform_after(SAVE_SECONDS, save_when_quiet, NULL);
    }
}

static void apply(Settings settings) {
    Settings before = own.shown;

    for (SettingId id = 0; id < SETTING_COUNT; id++) {
        bool same = settings_same(id, &settings, &own.working);
        own.unsaved[id] = own.unsaved[id] && same;
        own.lacking[id] = own.lacking[id] && same;

        if (!own.unsaved[id]) {
            settings_copy(id, &settings, &own.shown);
        }
    }

    own.working = settings;

    if (any(own.unsaved)) {
        // The file may have been wrong when the setting was changed.
        save_soon();
    }

    change_view(&before.view, &own.shown.view);
}

static void read_settings(void) {
    // While Swan writes the file itself, it isn't news. It is read when that is done.
    if (own.writing) {
        return;
    }

    FileStamp now = platform_stamp(own.path);

    if (same_stamp(now, own.stamp)) {
        return;
    }

    own.stamp = now;
    hide_failures(FILE_NAME);
    Settings settings = own.working;

    if (exists(now)) {
        LoadedFile file;
        char error[ERROR_LIMIT];

        if (!document_load(own.path, &file, error)) {
            // No file has this stamp, so the next check tries again.
            own.stamp = (FileStamp){.file = -1};
            report(error);
            return;
        }

        own.stamp = file.stamp;
        bool readable = settings_read(file.bytes, file.length, &settings, report);
        free(file.bytes);

        if (!readable) {
            return;
        }
    } else {
        settings = settings_default();
    }

    apply(settings);
}

static void linked_changed(void *context, const char *path) {
    // Only this folder matters, not the rest of what may be a large project. A watch can't end itself, so the link
    // isn't followed again here.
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
        // Watching begins before the file is read, so that no change is missed.
        own.watch = own.watch ? own.watch : platform_watch(own.folder, folder_changed, NULL);
        follow_linked_file();
        check_themes(own.folder);
        read_settings();
    }
}

void start_settings(void) {
    own.working = settings_default();
    own.shown = own.working;
    show_theme(own.shown.view.theme, own.shown.view.appearance);
    own.folder = platform_config_folder();

    if (own.folder) {
        size_t size = strlen(own.folder) + sizeof "/" FILE_NAME;
        own.path = allocate(size);
        snprintf(own.path, size, "%s/" FILE_NAME, own.folder);
        // Only a folder that exists can be watched.
        platform_make_folder(own.folder);
    }

    check_settings();
}

static SaveJob *job_for(char *bytes, size_t length, bool byte_order_mark) {
    Buffer *text = buffer_new(bytes, length);
    SaveJob *job = save_job_new(own.path, text, byte_order_mark, 0);
    buffer_free(text);
    // If this fails, the write reports it.
    platform_make_folder(own.folder);

    return job;
}

void open_settings(void) {
    if (!own.path) {
        return;
    }

    if (own.writing) {
        own.open_when_written = true;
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

static void choose(SettingId id, const Settings *chosen) {
    Settings before = own.shown;
    settings_copy(id, chosen, &own.shown);
    own.unsaved[id] = true;
    save_soon();
    change_view(&before.view, &own.shown.view);
}

void choose_theme(const char *name) {
    Settings chosen = {0};
    snprintf(chosen.view.theme, sizeof chosen.view.theme, "%s", name);
    choose(SETTING_THEME, &chosen);
    preview_theme(NULL);
}

void choose_appearance(AppearanceSetting appearance) {
    choose(SETTING_APPEARANCE, &(Settings){.view = {.appearance = appearance}});
}

void zoom_to(float size) {
    // Two decimals, so that the file has the same size as the window.
    set_font_size(roundf(size * 100) / 100);
    own.shown.view.font_size = app.font_size;
    own.unsaved[SETTING_FONT_SIZE] = true;
    save_soon();
}

static char *text_in(const Editor *editor, size_t *length) {
    *length = buffer_length(editor->buffer);
    char *text = allocate(*length);
    buffer_read(editor->buffer, 0, *length, text);

    return text;
}

static bool find_edit(const Editor *editor, SettingId id, SettingEdit *edit) {
    size_t length;
    char *text = text_in(editor, &length);
    bool possible = settings_edit(text, length, id, &own.working, edit);
    free(text);

    return possible;
}

static bool change_text(Editor *editor, SettingId id) {
    SettingEdit edit;
    bool possible = find_edit(editor, id, &edit);

    if (possible && edit.text[0]) {
        editor_checkpoint(editor, EDIT_OTHER, edit.start);
        editor_change(editor, edit.start, edit.end, edit.text, strlen(edit.text));
    }

    return possible;
}

// The user can have written another value into the tab since the choice, and then that one is newer.
static bool has_newer_value(const Editor *editor, SettingId id) {
    char value[SETTING_VALUE_LIMIT];
    size_t length;
    char *text = text_in(editor, &length);
    settings_value(text, length, id, value);
    free(text);

    return *value && strcmp(value, own.outdated[id]) != 0;
}

static void show_filled_in(Tab *tab, uint64_t before) {
    Side *side = side_of(tab);

    if (tab == current_tab()) {
        refresh(before);
        update_title();
    } else if (side->editor.revision != before) {
        syntax_update(side->syntax, side->editor.buffer);

        if (is_modified(tab)) {
            schedule_recovery();
        }
    }
}

// Without this, saving the tab later would take the change back.
static void change_tab(Tab *tab, FileStamp stamp) {
    Side *side = side_of(tab);
    bool modified = is_modified(tab);
    bool written = !same_stamp(side->stamp, stamp);
    uint64_t before = side->editor.revision;
    side->stamp = stamp;

    for (SettingId id = 0; id < SETTING_COUNT; id++) {
        bool lacked = own.lacking[id] && own.lacking_tab == tab->id;
        own.lacking[id] = own.writes[id] ? !change_text(&side->editor, id) : lacked;

        if (own.lacking[id] && !lacked) {
            memcpy(own.outdated[id], own.replaced_values[id], SETTING_VALUE_LIMIT);
        }
    }

    own.lacking_tab = tab->id;

    if (!modified) {
        tab->saved = side->editor.revision;
    } else if (written) {
        // No revision has what is in the file now.
        tab->saved = 0;
    }

    show_filled_in(tab, before);
}

static bool lacks_settings(Tab *tab) {
    return own.lacking_tab == tab->id && tab_of(own.path) == tab;
}

void complete_settings(Tab *tab) {
    if (!lacks_settings(tab)) {
        return;
    }

    Editor *editor = &side_of(tab)->editor;
    uint64_t before = editor->revision;

    for (SettingId id = 0; id < SETTING_COUNT; id++) {
        own.lacking[id] = own.lacking[id] && !has_newer_value(editor, id) && !change_text(editor, id);
    }

    show_filled_in(tab, before);
}

void settings_reloaded(Tab *tab) {
    SettingEdit edit;

    for (SettingId id = 0; lacks_settings(tab) && id < SETTING_COUNT; id++) {
        own.lacking[id] = own.lacking[id] && !find_edit(&side_of(tab)->editor, id, &edit);
    }
}

static void settings_written(void *context) {
    if (wait_for_answer(settings_written, context)) {
        return;
    }

    SaveJob *job = context;

    // Swan may have stopped.
    if (own.writing != job) {
        save_job_free(job);
        return;
    }

    Tab *tab = tab_of(own.path);
    bool waits = tab && tab->save == job;
    bool opens = own.open_when_written;
    own.writing = NULL;
    own.open_when_written = false;

    if (job->succeeded) {
        for (SettingId id = 0; id < SETTING_COUNT; id++) {
            if (own.writes[id]) {
                settings_copy(id, &own.written, &own.working);
            }
        }

        if (tab && exists(own.replaced) && same_stamp(side_of(tab)->stamp, own.replaced)) {
            change_tab(tab, job->stamp);
        }
    } else {
        for (SettingId id = 0; id < SETTING_COUNT; id++) {
            own.unsaved[id] = own.unsaved[id] || own.writes[id];
        }
    }

    check_settings();

    if (!job->succeeded) {
        char problem[ERROR_LIMIT];
        snprintf(problem, sizeof problem, "Couldn’t save the settings. %.200s", job->error);
        report(problem);
    }

    save_job_free(job);

    if (opens) {
        open_settings();
    }

    if (waits) {
        go_on_saving(tab);
    } else {
        go_on_closing();
    }
}

// What can't be edited stays unsaved, so that Swan tries again once the file is right. Returns whether the text changed.
static bool edit_file(LoadedFile *file) {
    bool changed = false;
    own.written = own.shown;

    for (SettingId id = 0; id < SETTING_COUNT; id++) {
        SettingEdit edit;
        settings_value(file->bytes, file->length, id, own.replaced_values[id]);
        own.writes[id] = own.unsaved[id] && settings_edit(file->bytes, file->length, id, &own.shown, &edit);
        own.unsaved[id] = own.unsaved[id] && !own.writes[id];

        if (own.writes[id] && edit.text[0]) {
            char *edited = settings_edited(file->bytes, file->length, &edit, &file->length);
            free(file->bytes);
            file->bytes = edited;
            changed = true;
        }
    }

    return changed;
}

static void save(bool now) {
    // What somebody wrote into the file since then wins.
    check_settings();

    if (!any(own.unsaved) || !own.path) {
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

    if (!edit_file(&file)) {
        free(file.bytes);

        if (tab && any(own.writes) && exists(file.stamp) && same_stamp(side_of(tab)->stamp, file.stamp)) {
            change_tab(tab, file.stamp);
        }

        return;
    }

    own.replaced = file.stamp;
    own.writing = job_for(file.bytes, file.length, file.byte_order_mark);

    if (now) {
        save_job_run(own.writing);
        settings_written(own.writing);
    } else {
        platform_background(save_job_run, settings_written, own.writing);
    }
}

void save_settings(void) {
    save(true);
}

bool is_saving_settings(void) {
    return own.writing;
}

bool wait_for_settings(Tab *tab) {
    if (!own.writing || tab_of(own.path) != tab) {
        return false;
    }

    tab->save = own.writing;
    tab->save_again = true;

    return true;
}

void stop_settings(void) {
    stop_theming();
    platform_unwatch(own.watch);
    platform_unwatch(own.linked_watch);
    free(own.folder);
    free(own.path);
    free(own.linked);
    memset(&own, 0, sizeof own);
}
