#include "starting.h"

#include "language/definitions.h"
#include "language/previewing.h"
#include "opening.h"
#include "searching.h"
#include "sides.h"
#include "workspace.h"

static bool shown;

void show_start(void) {
    close_preview();
    close_find();

    if (app.right.path) {
        close_right();
    }

    set_document(NULL, 0, NULL, (FileStamp){0}, false);

    shown = true;
    platform_show_start(workspace_name());
}

void leave_start(void) {
    if (shown) {
        shown = false;
        platform_hide_start();
    }
}

bool is_starting(void) {
    return shown;
}

void stop_starting(void) {
    shown = false;
}
