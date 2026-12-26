#include "actions/action.h"
#include "documents/document.h"
#include "documents/opening.h"
#include "documents/saving.h"
#include "sides.h"

#include <stdio.h>
#include <stdlib.h>

static void reload(void) {
    if (!app.left.path) {
        return;
    }

    LoadedFile file;
    char error[ERROR_LIMIT];

    // Reading comes first, so that a file that can't be read costs nobody their changes.
    if (!document_load(app.left.path, &file, error)) {
        char title[ERROR_LIMIT];
        snprintf(title, sizeof title, "Couldn’t reload “%.150s”", name_of(app.left.path));
        tell(title, error);
        return;
    }

    if (!may_discard(false)) {
        free(file.bytes);
        return;
    }

    server_close(app.server);
    app.server = NULL;
    show_newer(file);
    reload_right_if_changed();
}

ACTION(reload);
