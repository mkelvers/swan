#include "starting.h"

#include "tabs.h"
#include "workspace.h"

static bool shown;

void update_start(void) {
    bool needed = !current_tab() && !workspace_folder();

    if (needed && !shown) {
        platform_show_start();
    } else if (!needed && shown) {
        platform_hide_start();
    }

    shown = needed;
}

bool is_starting(void) {
    return shown;
}

void update_title(void) {
    Tab *tab = current_tab();

    if (tab) {
        platform_title(app.left.path, is_modified(tab));
    } else if (workspace_folder()) {
        platform_title(workspace_folder(), false);
    }
}

void stop_starting(void) {
    shown = false;
}
