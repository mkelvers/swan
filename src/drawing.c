#include "drawing.h"

#include "actions/commanding.h"
#include "app.h"
#include "blinking.h"
#include "documents/changes.h"
#include "documents/choosing.h"
#include "documents/old_lines.h"
#include "documents/starting.h"
#include "documents/tabs.h"
#include "language/information.h"
#include "language/linking.h"
#include "language/suggesting.h"
#include "language/syntax/syntax.h"
#include "language/uses.h"
#include "notice.h"
#include "searching.h"
#include "sidebar/dragging.h"
#include "sidebar/menu.h"
#include "sidebar/sidebar.h"
#include "view/draw.h"

#include <stdlib.h>
#include <string.h>

static struct {
    Frame frame;
    bool dark;
} drawing;

void app_set_dark(bool dark) {
    drawing.dark = dark;
    platform_redraw();
}

static void draw_document(const Theme *theme) {
    const Side *side = &app.left;
    size_t length;
    char *query = visible_query(&length);
    DrawOptions options = {.syntax = side->syntax, .query = query, .query_length = length};
    options.cursor_visible = cursor_visible() && focused() == &side->editor && !in_sidebar();
    options.problems = server_problems(app.server, side->path, &options.problem_count);
    options.message_visible = !is_typing() && !has_popup() && !suggestions_visible();
    options.uses = visible_uses(&options.use_count);
    options.link = visible_link();
    prepare_changes(&options);

    if (current_listing()) {
        prepare_listing(&options);
    }

    size_t first = drawing.frame.count;
    draw_editor(&drawing.frame, &app.left.view, &side->editor, theme, options);
    frame_move(&drawing.frame, first, side->x, side->y);
    free(query);
    // After the text, because the bar covers lines that are scrolled half out of view.
    draw_tabs(&drawing.frame, theme);
    // After the tabs, because it covers those that are scrolled to the side.
    draw_sidebar(&drawing.frame, theme);
    draw_open_popup(&drawing.frame, theme);
    draw_find(&drawing.frame, theme, cursor_visible() && focused() == find_field() && !in_sidebar());
    draw_visible_suggestions(&drawing.frame, theme);
}

const Theme *current_theme(void) {
    return theme_for(drawing.dark);
}

const Frame *app_draw(void) {
    const Theme *theme = current_theme();
    follow_changes();
    frame_begin(&drawing.frame, theme->background);

    if (current_tab()) {
        draw_document(theme);
    } else {
        draw_sidebar(&drawing.frame, theme);
    }

    if (!is_starting()) {
        frame_rectangle(&drawing.frame, 0, 0, app.width, 1, theme->border);
    }

    draw_notice(&drawing.frame, theme);
    draw_dragged_files(&drawing.frame, theme);
    draw_open_menu(&drawing.frame, theme);
    draw_open_panel(&drawing.frame, theme, cursor_visible());
    syntax_frame_drawn();

    return &drawing.frame;
}

void stop_drawing(void) {
    frame_free(&drawing.frame);
    memset(&drawing, 0, sizeof drawing);
}
