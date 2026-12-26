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
#include "language/previewing.h"
#include "language/suggesting.h"
#include "language/syntax/install.h"
#include "mouse.h"
#include "searching.h"
#include "sidebar/sidebar.h"
#include "typing.h"
#include "workspace.h"

#include <stdlib.h>

void app_resize(float width, float height, float scale) {
    bool scale_changed = scale != app.left.view.scale;

    if (scale_changed || width != app.width || height != app.height) {
        close_suggestions();
        close_preview();
    }

    app.width = width;
    app.height = height;

    if (scale_changed) {
        app.left.view.scale = scale;
        app.right.view.scale = scale;
        app.left.view.font = platform_font(app.font_size, scale);
        app.right.view.font = app.left.view.font;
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
        reload_right_if_changed();
        refresh_sidebar();
    } else {
        app_mouse_leave();
    }

    restart_blink();
    platform_redraw();
}

float app_sidebar_width(void) {
    return sidebar_space();
}

void app_start(const char *path) {
    set_active(true);
    app.font_size = DEFAULT_FONT_SIZE;
    app.width = 800;
    app.height = 600;
    app.left.view = (View){.scale = 2, .font = platform_font(DEFAULT_FONT_SIZE, 2)};
    app.right.view = app.left.view;
    app.side = &app.left;
    editor_open(&app.left.editor, NULL, 0);
    editor_open(&app.right.editor, NULL, 0);
    start_previewing();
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

    install_languages(language_installed);
}

void app_stop(void) {
    close_suggestions();
    server_close(app.server);
    stop_previewing();
    stop_starting();
    stop_workspace();
    stop_sidebar();
    stop_searching();
    stop_panel();
    stop_defining();
    stop_informing();
    stop_recovering();
    stop_choosing();
    stop_closing();
    stop_tabs();
    stop_typing();
    stop_mouse();
    stop_drawing();
    stop_blinking();
    Side *sides[] = {&app.left, &app.right};

    for (int i = 0; i < 2; i++) {
        syntax_close(sides[i]->syntax);
        editor_close(&sides[i]->editor);
        free(sides[i]->path);
    }

    app = (App){0};
}
