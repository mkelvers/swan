#include "preview.h"

#include "editor/text/walk.h"
#include "scroll.h"

#include <math.h>
#include <string.h>

enum { ROW_LIMIT = 16, SHORTEST = 48, LONGEST_LINE = 1000, LINES_BELOW = 48, ROWS_AFTER = 4 };

static size_t columns_around(const Editor *editor, size_t line) {
    const Buffer *text = editor->buffer;
    size_t count = buffer_line_count(text);
    size_t widest = SHORTEST;

    for (size_t i = line > ROW_LIMIT ? line - ROW_LIMIT : 0; i < count && i < line + LINES_BELOW; i++) {
        size_t start = buffer_line_start(text, i);
        size_t end = buffer_line_end(text, i);
        size_t columns = end - start > LONGEST_LINE ? LONGEST_LINE
                                                    : walk_to_offset(text, i, end, editor->tab_width).column;
        widest = columns > widest ? columns : widest;
    }

    return widest;
}

Box preview_box(const View *window, Box anchor, const Editor *editor, size_t line) {
    const float margin = 8;
    float line_height = window->font.line_height;
    float around = source_header_height(window) + 2 * VIEW_TOP;
    size_t count = buffer_line_count(editor->buffer);
    float rows = (float)(count < ROW_LIMIT ? count : ROW_LIMIT);
    float above = anchor.y - margin - 2;
    float below = window->height - margin - anchor.y - anchor.height - 2;
    bool under = below >= around + rows * line_height || below >= above;
    float fitting = floorf(((under ? below : above) - around) / line_height);
    rows = fmaxf(1, fminf(rows, fitting));

    float code = (float)(columns_around(editor, line) + 1) * window->font.cell_width;
    float width = ceilf(view_text_left(window, editor) + code + SCROLLBAR_WIDTH);
    width = fmaxf(1, fminf(width, window->width - 2 * margin));
    float height = ceilf(around + rows * line_height);
    float left = fmaxf(margin, fminf(anchor.x - 12, window->width - margin - width));
    float top = under ? anchor.y + anchor.height + 2 : anchor.y - 2 - height;
    top = fmaxf(margin, fminf(top, window->height - margin - height));

    return (Box){view_snap(window, (double)left), view_snap(window, (double)top), width, height};
}

size_t preview_first_line(const View *view, const Buffer *text, size_t line) {
    size_t rows = (size_t)((view->height - 2 * VIEW_TOP) / view->font.line_height + 0.01f);
    size_t count = buffer_line_count(text);
    size_t before = rows > ROWS_AFTER ? rows - ROWS_AFTER : 0;
    size_t first = line;

    while (first > 0 && line - first < before && buffer_line_end(text, first - 1) > buffer_line_start(text, first - 1)) {
        first--;
    }

    size_t last = count > rows ? count - rows : 0;

    return first < last ? first : last;
}

void draw_preview(Frame *frame, Box box, View *view, const Editor *editor, const Theme *theme, const char *path,
                  DrawOptions options) {
    float header = box.height - view->height;
    // Its shade is all that sets it apart from the text behind it.
    Theme raised = *theme;
    raised.background = theme->raised;
    raised.current_line = theme->background;
    raised.border = theme->raised;
    frame_rectangle(frame, box.x, box.y, box.width, box.height, raised.background);
    size_t first = frame->count;
    draw_editor(frame, view, editor, &raised, options);
    frame_clip(frame, first, view->width, view->height);
    frame_move(frame, first, box.x, box.y + header);
    first = frame->count;
    const char *slash = strrchr(path, '/');
    draw_source_header(frame, view, &raised, slash ? slash + 1 : path, "", true);
    frame_clip(frame, first, box.width, header);
    frame_move(frame, first, box.x, box.y);
}
