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

Followers find_followers(const char *path) {
    Followers followers = {.path = duplicate(path), .list = allocate(tab_count() * sizeof(Follower))};
    char *place = real_place(path);

    for (size_t i = 0; i < tab_count(); i++) {
        const char *own = side_of(tab_at(i))->path;
        char *real = own ? platform_resolve(own) : NULL;
        const char *rest = own ? rest_of_path(path, own) : NULL;

        // The tab may have come from another path to the same folder.
        if (!rest && real) {
            rest = rest_of_path(place, real);
        }

        if (rest) {
            followers.list[followers.count++] = (Follower){tab_at(i)->id, duplicate(rest)};
        }

        free(real);
    }

    free(place);

    return followers;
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

    // The new name can be that of another language.
    if (tab == current_tab()) {
        open_language();
        update_title();
    } else {
        syntax_close(side->syntax);
        side->syntax = NULL;
    }

    // The recovery file has the path in it, so it has to be written again.
    tab->recovery_moved = tab->recovery;
    tab->recovery_revision = 0;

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

void free_followers(Followers *followers) {
    for (size_t i = 0; i < followers->count; i++) {
        free(followers->list[i].rest);
    }

    free(followers->list);
    free(followers->path);
    *followers = (Followers){0};
}
