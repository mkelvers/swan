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

static Followers followers_of(const char *path, const char *place, char *const *real_tabs) {
    Followers followers = {.path = duplicate(path), .list = allocate(tab_count() * sizeof(Follower))};

    for (size_t i = 0; i < tab_count(); i++) {
        const char *own = side_of(tab_at(i))->path;
        const char *rest = own ? rest_of_path(path, own) : NULL;

        // The tab may have come from another path to the same folder.
        if (!rest && real_tabs[i]) {
            rest = rest_of_path(place, real_tabs[i]);
        }

        if (rest) {
            followers.list[followers.count++] = (Follower){tab_at(i)->id, duplicate(rest)};
        }
    }

    return followers;
}

Followers *find_followers(const char *const *paths, size_t count) {
    Followers *all = allocate(count * sizeof *all);
    size_t tabs = tab_count();
    char **real_tabs = allocate(tabs * sizeof *real_tabs);
    char *folder = NULL;
    char *real_folder = NULL;

    for (size_t i = 0; i < tabs; i++) {
        const char *own = side_of(tab_at(i))->path;
        real_tabs[i] = own ? platform_resolve(own) : NULL;
    }

    for (size_t i = 0; i < count; i++) {
        char *next = folder_of(paths[i]);

        // Thousands of files are often in one folder, and to ask the disk for each would hold up the window.
        if (!folder || strcmp(folder, next) != 0) {
            free(real_folder);
            real_folder = platform_resolve(next);
        }

        free(folder);
        folder = next;
        char *place = path_in_folder(real_folder ? real_folder : folder, name_of(paths[i]));
        all[i] = followers_of(paths[i], place, real_tabs);
        free(place);
    }

    for (size_t i = 0; i < tabs; i++) {
        free(real_tabs[i]);
    }

    free(real_tabs);
    free(folder);
    free(real_folder);

    return all;
}

bool any_follower_saving(const Followers *followers) {
    for (size_t i = 0; i < followers->count; i++) {
        const Tab *tab = tab_with(followers->list[i].tab);

        if (tab && tab->save) {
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

void close_followers(const Followers *followers) {
    for (size_t i = 0; i < followers->count; i++) {
        Tab *tab = tab_with(followers->list[i].tab);

        if (tab) {
            remove_tab(tab);
        }
    }
}

void free_followers(Followers *all, size_t count) {
    for (size_t i = 0; all && i < count; i++) {
        for (size_t j = 0; j < all[i].count; j++) {
            free(all[i].list[j].rest);
        }

        free(all[i].list);
        free(all[i].path);
    }

    free(all);
}
