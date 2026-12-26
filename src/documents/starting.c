#include "starting.h"

#include "tabs.h"
#include "workspace.h"

static bool shown;

void update_start(void) {
    bool needed = !current_tab() && !workspace_folder();

    if (needed == shown) {
        return;
    }

    shown = needed;

    if (needed) {
        platform_show_start();
    } else {
        platform_hide_start();
    }
}

bool is_starting(void) {
    return shown;
}

void update_title(void) {
    Tab *tab = current_tab();

    // The tab already has the name of the file.
    if (workspace_folder()) {
        platform_title(workspace_folder(), tab && is_modified(tab));
    } else if (tab) {
        platform_title(tab->references ? display_name(tab) : app.left.path, is_modified(tab));
    }
}

void stop_starting(void) {
    shown = false;
}
