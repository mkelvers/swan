#include "app.h"

#include "actions/commanding.h"
#include "blinking.h"
#include "documents/choosing.h"
#include "documents/closing.h"
#include "documents/opening.h"
#include "documents/recovering.h"
#include "documents/starting.h"
#include "documents/tabs.h"
#include "drawing.h"
#include "language/definitions.h"
#include "language/information.h"
#include "language/installing.h"
#include "language/linking.h"
#include "language/project.h"
#include "language/suggesting.h"
#include "language/syntax/headers.h"
#include "language/uses.h"
#include "mouse.h"
#include "notice.h"
#include "searching.h"
#include "sidebar/sidebar.h"
#include "typing.h"
#include "view/file_icons.h"
#include "workspace.h"

#include <stdlib.h>

void app_resize(float width, float height, float scale) {
    bool scale_changed = scale != app.left.view.scale;

    if (scale_changed || width != app.width || height != app.height) {
        close_suggestions();
        leave_link();
    }

    app.width = width;
    app.height = height;

    if (scale_changed) {
        app.left.view.scale = scale;
        app.left.view.font = platform_font(app.font_size, scale);
    }

    place_sides();
    platform_redraw();
}

void app_set_active(bool active) {
    set_active(active);
    close_popup();
    close_suggestions();

    if (active) {
        reload_if_changed();
        refresh_sidebar();
        project_changed(NULL);
    } else {
        cancel_tab_drag();
        app_mouse_leave();
    }

    restart_blink();
    platform_redraw();
}

bool app_has_start(void) {
    return is_starting();
}

void app_start(const char *path) {
    set_active(true);
    app.font_size = DEFAULT_FONT_SIZE;
    app.width = 800;
    app.height = 600;
    app.left.view = (View){.scale = 2, .font = platform_font(DEFAULT_FONT_SIZE, 2)};
    editor_open(&app.left.editor, NULL, 0);
    headers_report_to(headers_known);
    start_searching();
    start_panel();
    place_sides();
    bool folder = path && platform_is_folder(path);

    // It comes before the tabs, as opening it later would close them.
    if (folder) {
        open_workspace(path);
        restart_sidebar();
    }

    update_start();
    update_title();
    restore_orphans();

    if (path && !folder) {
        app_open(path);
    }

    start_installing();
}

void app_stop(void) {
    headers_report_to(NULL);
    close_suggestions();
    server_close(app.server);
    stop_starting();
    stop_workspace();
    stop_sidebar();
    stop_file_icons();
    stop_searching();
    stop_panel();
    stop_defining();
    stop_project();
    stop_installing();
    stop_notice();
    stop_linking();
    stop_uses();
    stop_informing();
    stop_recovering();
    stop_choosing();
    stop_closing();
    stop_tabs();
    stop_typing();
    stop_mouse();
    stop_drawing();
    stop_blinking();
    syntax_close(app.left.syntax);
    editor_close(&app.left.editor);
    free(app.left.path);
    app = (App){0};
}
