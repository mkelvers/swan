#include "drawing.h"

#include "actions/commanding.h"
#include "app.h"
#include "blinking.h"
#include "documents/choosing.h"
#include "documents/starting.h"
#include "documents/tabs.h"
#include "language/definitions.h"
#include "language/information.h"
#include "language/previewing.h"
#include "language/suggesting.h"
#include "searching.h"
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

static void draw_side(Side *side, const Theme *theme, const char *query, size_t length) {
    bool focused_here = side == app.side;
    DrawOptions options = {.syntax = side->syntax, .cursor_visible = cursor_visible() && focused() == &side->editor};
    options.query = focused_here ? query : NULL;
    options.query_length = focused_here ? length : 0;
    options.problems = server_problems(app.server, side->path, &options.problem_count);
    options.message_visible = !is_typing() && !has_popup() && !suggestions_visible();
    Match marks[MARK_LIMIT];
    options.marks = marks;
    options.mark_count = marks_on(side, marks);
    draw_editor(&drawing.frame, &side->view, &side->editor, theme, options);
}

static void draw_right(const Theme *theme, const char *query, size_t length) {
    size_t first = drawing.frame.count;
    frame_rectangle(&drawing.frame, 0, 0, app.right.view.width, app.right.view.height, theme->background);
    draw_side(&app.right, theme, query, length);
    frame_move(&drawing.frame, first, app.right.x, app.right.y);
    first = drawing.frame.count;
    draw_source_header(&drawing.frame, &app.right.view, theme, app.right.path, app.side == &app.right);
    frame_move(&drawing.frame, first, app.right.x, app.left.y);
    frame_rectangle(&drawing.frame, app.right.x - 1, app.left.y, 1, app.left.view.height, theme->border);
}

static void draw_document(const Theme *theme) {
    size_t length;
    char *query = visible_query(&length);
    size_t first = drawing.frame.count;
    draw_side(&app.left, theme, query, length);
    frame_move(&drawing.frame, first, app.left.x, app.left.y);

    if (app.right.path) {
        draw_right(theme, query, length);
    }

    free(query);
    // Lines that are scrolled half out of view go under it.
    draw_tabs(&drawing.frame, theme);
    // So do tabs that are scrolled to the side.
    draw_sidebar(&drawing.frame, theme);
    draw_open_popup(&drawing.frame, theme);
    draw_find(&drawing.frame, theme, cursor_visible() && !has_panel());
    draw_open_preview(&drawing.frame, theme);
    draw_visible_suggestions(&drawing.frame, theme);
}

const Frame *app_draw(void) {
    const Theme *theme = theme_for(drawing.dark);
    frame_begin(&drawing.frame, theme->background);

    if (current_tab()) {
        draw_document(theme);
    } else {
        draw_sidebar(&drawing.frame, theme);
    }

    // The line below the title bar.
    if (!is_starting()) {
        frame_rectangle(&drawing.frame, 0, 0, app.width, 1, theme->border);
    }

    draw_open_panel(&drawing.frame, theme, cursor_visible());

    return &drawing.frame;
}

void stop_drawing(void) {
    frame_free(&drawing.frame);
    memset(&drawing, 0, sizeof drawing);
}
