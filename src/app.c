#include "app.h"

#include "actions/commanding.h"
#include "blinking.h"
#include "documents/changes.h"
#include "documents/choosing.h"
#include "documents/closing.h"
#include "documents/marking.h"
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
#include "language/syntax/languages.h"
#include "language/syntax/syntax.h"
#include "language/uses.h"
#include "mouse.h"
#include "notice.h"
#include "schema.h"
#include "searching.h"
#include "settings/applying.h"
#include "sidebar/dragging.h"
#include "sidebar/menu.h"
#include "sidebar/sidebar.h"
#include "typing.h"
#include "view/file_icons.h"
#include "view/theme.h"
#include "workspace.h"

#include <stdlib.h>

void app_resize(float width, float height, float scale) {
    bool scale_changed = scale != app.left.view.scale;

    if (scale_changed || width != app.width || height != app.height) {
        close_suggestions();
        close_menu();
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
    close_menu();

    if (active) {
        reload_if_changed();
        check_settings();
        refresh_sidebar();
        refresh_marks();
        refresh_changes();
    } else {
        cancel_drag();
        app_mouse_leave();
    }

    restart_blink();
    platform_redraw();
}

bool app_has_start(void) {
    return is_starting();
}

static void programs_found(void) {
    start_servers();
    start_installing();
}

void app_prepare(void) {
    languages_report_to(show_failure);
    syntax_prepare();
}

void app_start(const char *const *paths, size_t count) {
    start_themes();
    set_active(true);
    app.font_size = FONT_SIZE_DEFAULT;
    app.width = 800;
    app.height = 600;
    app.left.view = (View){.scale = 2, .font = platform_font(app.font_size, 2)};
    editor_open(&app.left.editor, NULL, 0);
    start_searching();
    start_panel();
    place_sides();
    start_settings();
    const char *folder = folder_to_open(paths, count);

    // Before the tabs, because opening the workspace later would close them.
    if (folder) {
        open_workspace(folder);
        restart_sidebar();
    }

    update_start();
    update_title();
    restore_orphans();

    if (!folder) {
        app_open_all(paths, count);
    }

    update_schema();
    platform_find_programs(programs_found);
}

void app_stop(void) {
    close_suggestions();
    server_close(app.server);
    app.server = NULL;
    stop_servers();
    stop_starting();
    stop_workspace();
    cancel_files();
    stop_sidebar();
    stop_settings();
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
    stop_marking();
    stop_changes();
    stop_typing();
    stop_mouse();
    stop_drawing();
    stop_blinking();
    syntax_close(app.left.syntax);
    editor_close(&app.left.editor);
    free(app.left.path);
    app = (App){0};
}
