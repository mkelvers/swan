#include "layout.h"

#include "editor/text/unicode.h"
#include "editor/text/walk.h"

#include <math.h>

float view_snap(const View *view, double value) {
    return (float)(floor(value * (double)view->scale + 0.5) / (double)view->scale);
}

float view_text_left(const View *view, const Editor *editor) {
    size_t digits = 1;
    size_t highest = view->highest_number > 0 ? view->highest_number : buffer_line_count(editor->buffer);

    for (size_t lines = highest; lines >= 10; lines /= 10) {
        digits++;
    }

    digits = digits < 3 ? 3 : digits;

    return view_snap(view, 16.0 + (double)(digits + 2) * (double)view->font.cell_width);
}

float view_line_top(const View *view, size_t line) {
    return view_snap(view, (double)VIEW_TOP + (double)view_row(view, line) * (double)view->font.line_height -
                               view->scroll_y);
}

size_t view_row(const View *view, size_t line) {
    return line >= view->gap_line ? line + view->gap_rows : line;
}

size_t view_line_in(const View *view, size_t row) {
    if (row < view->gap_line) {
        return row;
    }

    return row < view->gap_line + view->gap_rows ? view->gap_line : row - view->gap_rows;
}

size_t view_page(const View *view) {
    float lines = view->height / view->font.line_height;

    return lines > 2.0f ? (size_t)lines - 1 : 1;
}

size_t view_offset_at(const View *view, const Editor *editor, float x, float y) {
    double top = (double)y - (double)VIEW_TOP + view->scroll_y;
    double left = (double)(x - view_text_left(view, editor)) + view->scroll_x;
    size_t last = buffer_line_count(editor->buffer) - 1;

    if (top < 0) {
        return 0;
    }

    size_t row = (size_t)(top / (double)view->font.line_height);
    size_t line = view_line_in(view, row);

    if (line > last) {
        return buffer_length(editor->buffer);
    }

    if (left <= 0 || row != view_row(view, line)) {
        return buffer_line_start(editor->buffer, line);
    }

    double column = left / (double)view->font.cell_width;
    Place place = walk_to_column(editor->buffer, line, (size_t)column, editor->tab_width);
    char cluster[CLUSTER_LIMIT];
    size_t size = walk_cluster(editor->buffer, place.offset, cluster);

    if (size == 0 || place.offset >= buffer_line_end(editor->buffer, line)) {
        return place.offset;
    }

    double width = (double)walk_columns(cluster, size, place.column, editor->tab_width);
    bool past_middle = column - (double)place.column > width / 2;

    return past_middle ? place.offset + size : place.offset;
}

bool view_character_at(const View *view, const Editor *editor, float x, float y, size_t *offset) {
    double top = (double)y - (double)VIEW_TOP + view->scroll_y;
    double left = (double)(x - view_text_left(view, editor)) + view->scroll_x;

    if (top < 0 || x < view_text_left(view, editor) || x >= view->width) {
        return false;
    }

    size_t row = (size_t)(top / (double)view->font.line_height);
    size_t line = view_line_in(view, row);

    if (line >= buffer_line_count(editor->buffer) || row != view_row(view, line)) {
        return false;
    }

    size_t column = (size_t)(left / (double)view->font.cell_width);
    *offset = walk_to_column(editor->buffer, line, column, editor->tab_width).offset;

    return *offset < buffer_line_end(editor->buffer, line);
}

Box view_character(const View *view, const Editor *editor, size_t offset) {
    size_t line = buffer_line_at(editor->buffer, offset);
    size_t column = walk_to_offset(editor->buffer, line, offset, editor->tab_width).column;
    double x = (double)view_text_left(view, editor) + (double)column * (double)view->font.cell_width - view->scroll_x;

    return (Box){view_snap(view, x), view_line_top(view, line), view->font.cell_width, view->font.line_height};
}

size_t view_composed(const Editor *editor, size_t length, size_t column) {
    const Composition *composition = &editor->composition;

    for (size_t i = 0; i < length;) {
        size_t size = unicode_cluster(composition->text + i, composition->length - i);
        column += walk_columns(composition->text + i, size, column, editor->tab_width);
        i += size;
    }

    return column;
}

Box view_cursor(const View *view, const Editor *editor) {
    size_t head = editor->selections[0].head;
    size_t line = buffer_line_at(editor->buffer, head);
    size_t column = walk_to_offset(editor->buffer, line, head, editor->tab_width).column;
    column = view_composed(editor, editor->composition.cursor, column);
    double x = (double)view_text_left(view, editor) + (double)column * (double)view->font.cell_width - view->scroll_x;

    return (Box){view_snap(view, x), view_line_top(view, line), 2, view->font.line_height};
}
