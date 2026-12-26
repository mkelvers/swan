#include "popup.h"

#include "editor/text/allocate.h"
#include "editor/text/unicode.h"
#include "editor/text/walk.h"

#include <math.h>
#include <string.h>

enum { COLUMN_LIMIT = 80, ROW_LIMIT = 16, TAB_WIDTH = 4 };

typedef struct {
    size_t start;
    size_t end;
    size_t next;
    size_t columns;
} TextRow;

// Breaks after the last space that fits, or in the middle of a word that is longer than the row.
static TextRow next_row(const char *text, size_t length, size_t start, size_t limit) {
    TextRow row = {start, start, start, 0};
    TextRow broken = row;

    while (row.end < length && text[row.end] != '\n') {
        size_t size = unicode_cluster(text + row.end, length - row.end);
        size_t columns = walk_columns(text + row.end, size, row.columns, TAB_WIDTH);
        bool space = text[row.end] == ' ';

        if (space) {
            broken = row;
            broken.next = row.end + 1;
        }

        if (row.columns + columns > limit && row.end > start) {
            bool found = broken.end > start;
            row.next = row.end;

            return found ? broken : row;
        }

        row.end += size;
        row.columns += columns;
    }

    row.next = row.end < length ? row.end + 1 : length;

    return row;
}

typedef struct {
    TextRow *rows;
    size_t count;
    size_t visible;
    Box box;
} Layout;

static const float across = 12;
static const float down = 8;

static Layout lay_out(const View *view, Box anchor, const char *text) {
    const float margin = 8;
    float cell = view->font.cell_width;
    float line_height = view->font.line_height;
    float room = (view->width - 2 * (across + margin)) / cell;
    size_t limit = room < 1 ? 1 : room > COLUMN_LIMIT ? COLUMN_LIMIT : (size_t)room;
    size_t length = strlen(text);
    size_t capacity = 0;
    size_t widest = 0;
    Layout layout = {0};

    while (length > 0 && (text[length - 1] == '\n' || text[length - 1] == ' ')) {
        length--;
    }

    for (size_t start = 0; start < length; start = layout.rows[layout.count++].next) {
        if (layout.count == capacity) {
            capacity = capacity ? capacity * 2 : ROW_LIMIT;
            layout.rows = reallocate(layout.rows, capacity * sizeof *layout.rows);
        }

        TextRow row = next_row(text, length, start, limit);
        layout.rows[layout.count] = row;
        widest = row.columns > widest ? row.columns : widest;
    }

    float above = anchor.y - margin;
    float below = view->height - margin - anchor.y - anchor.height;
    size_t wanted = layout.count < ROW_LIMIT ? layout.count : ROW_LIMIT;
    bool under = below >= (float)wanted * line_height + 2 * down || below >= above;
    float space = ((under ? below : above) - 2 * down) / line_height;
    size_t fitting = space < 1 ? 1 : (size_t)space;
    layout.visible = wanted < fitting ? wanted : fitting;

    float width = ceilf((float)widest * cell) + 2 * across;
    float height = (float)layout.visible * line_height + 2 * down;
    float left = fmaxf(margin, fminf(anchor.x - across, view->width - margin - width));
    float top = under ? anchor.y + anchor.height + 2 : anchor.y - height - 2;
    layout.box = (Box){view_snap(view, (double)left), view_snap(view, (double)top), width, height};

    return layout;
}

Box popup_box(const View *view, Box anchor, const char *text, size_t *limit) {
    Layout layout = lay_out(view, anchor, text);
    *limit = layout.count - layout.visible;
    free(layout.rows);

    return layout.box;
}

void draw_popup(Frame *frame, const View *view, const Theme *theme, Box anchor, const char *text, size_t top) {
    Layout layout = lay_out(view, anchor, text);
    Box box = layout.box;
    float cell = view->font.cell_width;
    float line_height = view->font.line_height;

    if (layout.count > 0) {
        frame_rectangle(frame, box.x - 1, box.y - 1, box.width + 2, box.height + 2, theme->border);
        frame_rectangle(frame, box.x, box.y, box.width, box.height, theme->raised);
    }

    top = top < layout.count - layout.visible ? top : layout.count - layout.visible;

    for (size_t i = 0; i < layout.visible; i++) {
        TextRow row = layout.rows[top + i];
        float y = box.y + down + (float)i * line_height;
        size_t column = 0;

        for (size_t j = row.start; j < row.end;) {
            size_t size = unicode_cluster(text + j, row.end - j);
            size_t columns = walk_columns(text + j, size, column, TAB_WIDTH);

            if ((unsigned char)text[j] > ' ') {
                float x = view_snap(view, (double)(box.x + across) + (double)column * (double)cell);
                frame_character(frame, x, y, (float)columns * cell, line_height, theme->text, text + j, size);
            }

            column += columns;
            j += size;
        }
    }

    if (layout.count > layout.visible) {
        float track = box.height - 2 * down;
        float height = track * (float)layout.visible / (float)layout.count;
        float y = box.y + down + track * (float)top / (float)layout.count;
        frame_rectangle(frame, box.x + box.width - 5, view_snap(view, (double)y), 3, view_snap(view, (double)height),
                        theme->scrollbar);
    }

    free(layout.rows);
}
