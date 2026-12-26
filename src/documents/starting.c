#include "starting.h"

#include "editor/text/allocate.h"
#include "language/definitions.h"
#include "language/previewing.h"
#include "opening.h"
#include "searching.h"
#include "sides.h"

#include <string.h>

static struct {
    bool shown;
    char *folder;
} start;

void show_start(const char *folder) {
    close_preview();
    close_find();

    if (app.right.path) {
        close_right();
    }

    set_document(NULL, 0, NULL, (FileStamp){0}, false);

    if (folder) {
        char *own = duplicate(folder);
        free(start.folder);
        start.folder = own;
    }

    start.shown = true;
    platform_show_start(start.folder);
}

void leave_start(void) {
    if (start.shown) {
        start.shown = false;
        platform_hide_start();
    }
}

bool is_starting(void) {
    return start.shown;
}

const char *open_folder(void) {
    return start.folder;
}

void stop_starting(void) {
    free(start.folder);
    memset(&start, 0, sizeof start);
}
