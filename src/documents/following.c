#include "following.h"

#include "editor/text/allocate.h"
#include "language/definitions.h"
#include "opening.h"
#include "recovering.h"
#include "sides.h"
#include "starting.h"
#include "tabs.h"

#include <string.h>

char *real_place(const char *path) {
    char *folder = folder_of(path);
    char *real = platform_resolve(folder);
    char *place = path_in_folder(real ? real : folder, name_of(path));
    free(real);
    free(folder);

    return place;
}

static char *real_path(const char *path) {
    char *real = platform_resolve(path);

    return real ? real : real_place(path);
}

typedef struct {
    uint64_t tab;
    // From the folder on, or NULL if it isn't in there. The tab may have come from another path to the same folder.
    const char *rest;
    const char *real_rest;
} NearTab;

static const char *rest_in(const char *folder, const char *path) {
    const char *rest = path ? rest_of_path(folder, path) : NULL;

    return rest && *rest ? rest + 1 : NULL;
}

static size_t find_near(NearTab *near, char *const *real_tabs, const char *folder, const char *real_folder) {
    size_t count = 0;

    for (size_t i = 0; i < tab_count(); i++) {
        NearTab tab = {tab_at(i)->id, rest_in(folder, side_of(tab_at(i))->path), rest_in(real_folder, real_tabs[i])};

        if (tab.rest || tab.real_rest) {
            near[count++] = tab;
        }
    }

    return count;
}

bool are_together(const char *one, const char *other) {
    size_t length = (size_t)(name_of(one) - one);

    return (size_t)(name_of(other) - other) == length && strncmp(one, other, length) == 0;
}

static const char *rest_after(const char *name, size_t length, const char *path) {
    return path && strncmp(path, name, length) == 0 && (path[length] == '/' || !path[length]) ? path + length : NULL;
}

bool is_in_any(const char *const *paths, size_t count, const char *path) {
    char *real = real_path(path);
    char *real_folder = NULL;
    bool found = false;

    for (size_t i = 0; i < count && !found; i++) {
        if (i == 0 || !are_together(paths[i - 1], paths[i])) {
            char *folder = folder_of(paths[i]);
            free(real_folder);
            real_folder = real_path(folder);
            free(folder);
        }

        const char *name = name_of(paths[i]);
        found = rest_of_path(paths[i], path) || rest_after(name, strlen(name), rest_in(real_folder, real));
    }

    free(real);
    free(real_folder);

    return found;
}

Followers *find_followers(const char *const *paths, size_t count) {
    Followers *all = allocate(count * sizeof *all);
    size_t tabs = tab_count();
    char **real_tabs = allocate(tabs * sizeof *real_tabs);
    NearTab *near = allocate(tabs * sizeof *near);
    size_t near_count = 0;

    for (size_t i = 0; i < tabs; i++) {
        const char *own = side_of(tab_at(i))->path;
        real_tabs[i] = own ? real_path(own) : NULL;
    }

    for (size_t i = 0; i < count; i++) {
        const char *name = name_of(paths[i]);
        size_t length = strlen(name);

        // To ask the disk for each of thousands of files would hold up the window.
        if (i == 0 || !are_together(paths[i - 1], paths[i])) {
            char *folder = folder_of(paths[i]);
            char *real_folder = platform_resolve(folder);
            near_count = find_near(near, real_tabs, folder, real_folder ? real_folder : folder);
            free(real_folder);
            free(folder);
        }

        Followers *followers = &all[i];
        *followers = (Followers){.path = duplicate(paths[i])};

        for (size_t j = 0; j < near_count; j++) {
            const char *rest = rest_after(name, length, near[j].rest);
            rest = rest ? rest : rest_after(name, length, near[j].real_rest);

            if (rest) {
                followers->list = reallocate(followers->list, (followers->count + 1) * sizeof *followers->list);
                const Side *side = side_of(tab_with(near[j].tab));
                followers->list[followers->count++] =
                    (Follower){near[j].tab, side->editor.revision, duplicate(side->path), duplicate(rest)};
            }
        }
    }

    for (size_t i = 0; i < tabs; i++) {
        free(real_tabs[i]);
    }

    free(real_tabs);
    free(near);

    return all;
}

bool any_follower_saving(const Followers *followers) {
    for (size_t i = 0; i < followers->count; i++) {
        const Tab *tab = tab_with(followers->list[i].tab);

        if (tab && is_being_saved(tab)) {
            return true;
        }
    }

    return false;
}

size_t count_unsaved_followers(const Followers *followers) {
    size_t count = 0;

    for (size_t i = 0; i < followers->count; i++) {
        Tab *tab = tab_with(followers->list[i].tab);
        count += tab && is_modified(tab);
    }

    return count;
}

static void move_tab(Tab *tab, const char *to, const char *rest) {
    Side *side = side_of(tab);
    size_t size = strlen(to) + strlen(rest) + 1;
    free(side->path);
    side->path = allocate(size);
    snprintf(side->path, size, "%s%s", to, rest);

    if (tab == current_tab()) {
        open_language();
        update_title();
    } else {
        syntax_close(side->syntax);
        side->syntax = NULL;
    }

    outdate_recovery(tab);

    if (is_modified(tab)) {
        schedule_recovery();
    }
}

void move_followers(const Followers *followers, const char *to) {
    for (size_t i = 0; i < followers->count; i++) {
        Tab *tab = tab_with(followers->list[i].tab);

        if (tab) {
            move_tab(tab, to, followers->list[i].rest);
        }
    }

    move_visits(followers->path, to);

    if (followers->count > 0 && current_tab()) {
        close_unneeded_server();
    }
}

static bool may_go(Tab *tab, const Follower *follower) {
    const Side *side = side_of(tab);
    bool has_newer_text = is_modified(tab) && side->editor.revision != follower->revision;

    return !has_newer_text && !is_being_saved(tab) && strcmp(side->path, follower->path) == 0;
}

void close_followers(const Followers *followers) {
    for (size_t i = 0; i < followers->count; i++) {
        Tab *tab = tab_with(followers->list[i].tab);

        if (tab && may_go(tab, &followers->list[i])) {
            remove_tab(tab);
        }
    }
}

void free_followers(Followers *all, size_t count) {
    for (size_t i = 0; all && i < count; i++) {
        for (size_t j = 0; j < all[i].count; j++) {
            free(all[i].list[j].path);
            free(all[i].list[j].rest);
        }

        free(all[i].list);
        free(all[i].path);
    }

    free(all);
}
