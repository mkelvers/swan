#include "theming.h"

#include "documents/document.h"
#include "editor/text/allocate.h"
#include "notice.h"
#include "sidebar/tree.h"
#include "sides.h"
#include "view/theme.h"

#define FOLDER_NAME "themes"
#define ENDING ".toml"

typedef struct {
    char *file;
    FileStamp stamp;
    bool there;
    // Once the file has been right, a mistake in it leaves the theme as it was.
    bool usable;
    ThemeFile theme;
    char problem[ERROR_LIMIT];
} Custom;

static struct {
    Custom *themes;
    size_t count;
    char *folder_problem;
    char shown[THEME_MOST + 1];
    AppearanceSetting appearance;
    char *previewed;
    Appearance set;
} own;

static const Custom *other_with_name(const Custom *theme) {
    for (size_t i = 0; theme->usable && i < own.count; i++) {
        const Custom *other = &own.themes[i];

        if (other != theme && other->usable && strcmp(other->theme.name, theme->theme.name) == 0) {
            return other;
        }
    }

    return NULL;
}

static const ThemeFile *theme_named(const char *name) {
    if (strcmp(name, own_theme()->name) == 0) {
        return own_theme();
    }

    for (size_t i = 0; i < own.count; i++) {
        const Custom *theme = &own.themes[i];

        if (theme->usable && strcmp(theme->theme.name, name) == 0) {
            return other_with_name(theme) ? NULL : &theme->theme;
        }
    }

    return NULL;
}

static Appearance appearance_for(const ThemeFile *theme) {
    if (!theme->has_light || !theme->has_dark) {
        return theme->has_dark ? DARK_APPEARANCE : LIGHT_APPEARANCE;
    }

    switch (own.appearance) {
    case APPEARANCE_LIGHT:
        return LIGHT_APPEARANCE;
    case APPEARANCE_DARK:
        return DARK_APPEARANCE;
    case APPEARANCE_SYSTEM:
        break;
    }

    return SYSTEM_APPEARANCE;
}

static void update(void) {
    const ThemeFile *theme = own.previewed ? theme_named(own.previewed) : NULL;
    theme = theme ? theme : theme_named(own.shown);
    theme = theme ? theme : own_theme();
    Appearance appearance = appearance_for(theme);

    if (appearance == own.set && memcmp(theme_for(true), &theme->dark, sizeof theme->dark) == 0 &&
        memcmp(theme_for(false), &theme->light, sizeof theme->light) == 0) {
        return;
    }

    own.set = appearance;
    use_theme(theme);
    platform_appearance(appearance);
    platform_redraw();
}

static void report(void) {
    char text[4 * ERROR_LIMIT];
    hide_failures(FOLDER_NAME);

    if (own.folder_problem) {
        show_failure(FOLDER_NAME, own.folder_problem);
    }

    for (size_t i = 0; i < own.count; i++) {
        const Custom *theme = &own.themes[i];
        const Custom *other = other_with_name(theme);

        if (*theme->problem) {
            snprintf(text, sizeof text, "%s: %s", theme->file, theme->problem);
            show_failure(FOLDER_NAME, text);
        } else if (other) {
            snprintf(text, sizeof text, "%s: %s has the name “%s” too", theme->file, other->file, theme->theme.name);
            show_failure(FOLDER_NAME, text);
        }
    }

    if (!theme_named(own.shown)) {
        snprintf(text, sizeof text, "there is no theme called “%s”", own.shown);
        show_failure(FOLDER_NAME, text);
    }
}

static void read_theme(Custom *theme, const char *path) {
    LoadedFile file;
    ThemeFile read;
    *theme->problem = 0;

    if (!document_load(path, &file, theme->problem)) {
        // No file has this stamp, so the next check tries again.
        theme->stamp = (FileStamp){.file = -1};
        return;
    }

    theme->stamp = file.stamp;

    if (theme_read(file.bytes, file.length, own_theme(), &read, theme->problem)) {
        if (strcmp(read.name, own_theme()->name) == 0) {
            snprintf(theme->problem, sizeof theme->problem, "“%s” is Swan’s own theme, so this one needs another name",
                     read.name);
        } else {
            theme->theme = read;
            theme->usable = true;
        }
    }

    free(file.bytes);
}

static Custom *theme_in(const char *file) {
    for (size_t i = 0; i < own.count; i++) {
        if (strcmp(own.themes[i].file, file) == 0) {
            return &own.themes[i];
        }
    }

    own.themes = reallocate(own.themes, (own.count + 1) * sizeof *own.themes);
    own.themes[own.count] = (Custom){.file = duplicate(file), .stamp = {.file = -1}};

    return &own.themes[own.count++];
}

static bool is_theme(const FolderEntry *entry) {
    size_t length = strlen(entry->name);
    size_t ending = strlen(ENDING);

    return !entry->folder && entry->name[0] != '.' && length > ending &&
           strcmp(entry->name + length - ending, ENDING) == 0;
}

static bool check_file(const char *folder, const char *name) {
    Custom *theme = theme_in(name);
    char *path = path_in_folder(folder, name);
    bool changed = !same_stamp(platform_stamp(path), theme->stamp);
    theme->there = true;

    if (changed) {
        char before[ERROR_LIMIT];
        memcpy(before, theme->problem, sizeof before);
        read_theme(theme, path);
        // A file that can't be read is tried again each time, and only news if that ends in another way.
        changed = theme->stamp.file != -1 || strcmp(before, theme->problem) != 0;
    }

    free(path);

    return changed;
}

static bool forget_missing(void) {
    size_t kept = 0;

    for (size_t i = 0; i < own.count; i++) {
        Custom *theme = &own.themes[i];

        if (theme->there) {
            theme->there = false;
            own.themes[kept++] = *theme;
        } else {
            free(theme->file);
        }
    }

    bool changed = kept < own.count;
    own.count = kept;

    return changed;
}

void check_themes(const char *folder) {
    char *path = path_in_folder(folder, FOLDER_NAME);
    FolderEntry *entries = NULL;
    size_t count = 0;
    char problem[ERROR_LIMIT];
    bool readable = !platform_is_folder(path) || platform_list(path, &entries, &count, problem);
    bool changed = !readable != !!own.folder_problem;
    free(own.folder_problem);
    own.folder_problem = readable ? NULL : duplicate(problem);

    for (size_t i = 0; i < count; i++) {
        if (is_theme(&entries[i])) {
            changed |= check_file(path, entries[i].name);
        }

        free(entries[i].name);
    }

    if (readable) {
        changed |= forget_missing();
    }

    free(entries);
    free(path);

    if (changed) {
        report();
        update();
    }
}

void show_theme(const char *name, AppearanceSetting appearance) {
    bool other = strcmp(own.shown, name) != 0;
    snprintf(own.shown, sizeof own.shown, "%s", name);
    own.appearance = appearance;

    if (other) {
        report();
    }

    update();
}

const char *shown_theme(void) {
    return theme_named(own.shown) ? own.shown : own_theme()->name;
}

void preview_theme(const char *name) {
    char *previewed = name ? duplicate(name) : NULL;
    free(own.previewed);
    own.previewed = previewed;
    update();
}

static int compare(const void *one, const void *other) {
    return compare_names(*(char *const *)one, *(char *const *)other);
}

char **theme_names(size_t *count) {
    char **names = allocate((own.count + 1) * sizeof *names);
    *count = 0;
    names[(*count)++] = duplicate(own_theme()->name);

    for (size_t i = 0; i < own.count; i++) {
        const Custom *theme = &own.themes[i];

        if (theme->usable && !other_with_name(theme)) {
            names[(*count)++] = duplicate(theme->theme.name);
        }
    }

    qsort(names, *count, sizeof *names, compare);

    return names;
}

void stop_theming(void) {
    for (size_t i = 0; i < own.count; i++) {
        free(own.themes[i].file);
    }

    free(own.themes);
    free(own.folder_problem);
    free(own.previewed);
    memset(&own, 0, sizeof own);
}
