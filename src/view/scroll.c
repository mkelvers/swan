#include "scroll.h"

#include <math.h>

static double text_height(const View *view, const Editor *editor) {
    size_t rows = buffer_line_count(editor->buffer) + view->gap_rows + view->dots_at_end;

    return (double)rows * (double)view->font.line_height + 2 * (double)VIEW_TOP;
}

static double limit_y(const View *view, const Editor *editor) {
    if (editor->read_only) {
        return fmax(0, text_height(view, editor) - (double)view->height);
    }

    return (double)(buffer_line_count(editor->buffer) - 1 + view->gap_rows) * (double)view->font.line_height;
}

// scroll_with_blank can leave a list past its limit, and going back at once would move its lines under the mouse.
static double reach_y(const View *view, const Editor *editor) {
    double limit = limit_y(view, editor);

    return editor->read_only ? fmax(limit, view->scroll_y) : limit;
}

static double clamp(double value, double limit) {
    return fmax(0, fmin(value, fmax(0, limit)));
}

void scroll_by(View *view, const Editor *editor, double x, double y) {
    double visible = (double)(view->width - view_text_left(view, editor));
    double content = (double)(view->widest + 4) * (double)view->font.cell_width;
    double limit_x = fmax(content - visible, view->scroll_x);
    view->scroll_x = clamp(view->scroll_x + x, x > 0 ? limit_x : view->scroll_x);
    view->scroll_y = clamp(view->scroll_y + y, reach_y(view, editor));
}

void scroll_into_limit(View *view, const Editor *editor) {
    view->scroll_y = clamp(view->scroll_y, limit_y(view, editor));
}

double scroll_blank(const View *view, const Editor *editor) {
    return fmax(0, view->scroll_y + (double)view->height - text_height(view, editor));
}

void scroll_with_blank(View *view, const Editor *editor, double y, double blank) {
    view->scroll_y = clamp(y, text_height(view, editor) - (double)view->height + blank);
}

void scroll_to_cursor(View *view, const Editor *editor, Reveal reveal) {
    Box cursor = view_cursor(view, editor);
    double top = (double)(cursor.y - VIEW_TOP);
    double bottom = (double)(cursor.y + cursor.height + VIEW_TOP - view->height);
    double shift = 0;

    if (reveal == REVEAL_CENTER && (top < 0 || bottom > 0)) {
        shift = (double)(cursor.y - (view->height - cursor.height) / 2);
    } else if (top < 0) {
        shift = top;
    } else if (bottom > 0) {
        shift = bottom;
    }

    view->scroll_y = clamp(view->scroll_y + shift, reach_y(view, editor));

    double margin = 4 * (double)view->font.cell_width;
    double left = (double)(cursor.x - view_text_left(view, editor));
    double right = (double)(cursor.x - view->width) + margin;

    if (left < 0) {
        view->scroll_x = fmax(0, view->scroll_x + left - margin);
    } else if (right > 0) {
        view->scroll_x += right;
    }
}

Box scroll_handle(const View *view, const Editor *editor) {
    double limit = reach_y(view, editor);
    double content = limit + (double)view->height;

    if (text_height(view, editor) <= (double)view->height && view->scroll_y <= 0) {
        return (Box){0};
    }

    double height = fmax(28, (double)view->height * (double)view->height / content);
    double y = limit > 0 ? view->scroll_y / limit * ((double)view->height - height) : 0;

    return (Box){view->width - SCROLLBAR_WIDTH, view_snap(view, y), SCROLLBAR_WIDTH, view_snap(view, height)};
}

double scroll_map(const View *view, const Editor *editor, size_t line) {
    double limit = limit_y(view, editor);
    double travel = (double)(view->height - scroll_handle(view, editor).height);

    return limit > 0 ? (double)view_row(view, line) * (double)view->font.line_height / limit * travel : 0;
}

void scroll_drag(View *view, const Editor *editor, float y) {
    Box handle = scroll_handle(view, editor);
    double limit = limit_y(view, editor);
    double travel = (double)(view->height - handle.height);

    if (travel > 0) {
        view->scroll_y = clamp((double)y / travel * limit, limit);
    }
}
