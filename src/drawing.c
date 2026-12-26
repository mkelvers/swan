#include "drawing.h"

#include "actions/commanding.h"
#include "app.h"
#include "blinking.h"
#include "documents/starting.h"
#include "language/definitions.h"
#include "language/information.h"
#include "language/previewing.h"
#include "language/suggesting.h"
#include "searching.h"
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
    draw_source_header(&drawing.frame, &app.right.view, theme, app.right.path, "read only",
                       app.side == &app.right);
    frame_move(&drawing.frame, first, app.right.x, 0);
    frame_rectangle(&drawing.frame, app.right.x - 1, 0, 1, app.height, theme->border);
}

static void draw_document(const Theme *theme) {
    size_t length;
    char *query = visible_query(&length);
    draw_side(&app.left, theme, query, length);

    if (app.right.path) {
        draw_right(theme, query, length);
    }

    free(query);
    draw_open_popup(&drawing.frame, theme);
    draw_find(&drawing.frame, theme, cursor_visible() && !has_panel());
    draw_open_preview(&drawing.frame, theme);
    draw_visible_suggestions(&drawing.frame, theme);
}

const Frame *app_draw(void) {
    const Theme *theme = theme_for(drawing.dark);
    frame_begin(&drawing.frame, theme->background);

    if (!is_starting()) {
        draw_document(theme);
    }

    draw_open_panel(&drawing.frame, theme, cursor_visible());

    return &drawing.frame;
}

void stop_drawing(void) {
    frame_free(&drawing.frame);
    memset(&drawing, 0, sizeof drawing);
}
