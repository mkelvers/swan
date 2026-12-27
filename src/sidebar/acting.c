#include "acting.h"

#include "changing.h"
#include "platform/platform.h"
#include "sidebar.h"
#include "workspace.h"

#include <stdlib.h>

bool can_act(Act what) {
    if (!workspace_folder()) {
        return false;
    }

    switch (what) {
    case ACT_PASTE:
        return platform_has_files();
    case ACT_CUT:
    case ACT_COPY:
    case ACT_DUPLICATE:
    case ACT_DELETE:
        return selected_place() != SIZE_MAX;
    case ACT_RENAME:
        return false;
    case ACT_UNDO:
        return can_undo_change();
    case ACT_REDO:
        return can_redo_change();
    }

    return false;
}

void act(Act what) {
    if (!can_act(what)) {
        return;
    }

    size_t count;
    char **paths = selected_paths(&count);
    char *folder = selected_folder();

    switch (what) {
    case ACT_CUT:
    case ACT_COPY:
        platform_copy_files((const char *const *)paths, count, what == ACT_CUT);
        break;
    case ACT_PASTE:
        paste_files(folder);
        break;
    case ACT_DUPLICATE:
        duplicate_files(paths, count);
        break;
    case ACT_RENAME:
        break;
    case ACT_DELETE:
        delete_files(paths, count);
        break;
    case ACT_UNDO:
        undo_change();
        break;
    case ACT_REDO:
        redo_change();
        break;
    }

    free_paths(paths, count);
    free(folder);
}
