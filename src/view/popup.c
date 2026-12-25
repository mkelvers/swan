#include "popup.h"

#include "text/unicode.h"
#include "text/walk.h"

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

void draw_popup(Frame *frame, const View *view, const Theme *theme, Box anchor, const char *text) {
    const float across = 12;
    const float down = 8;
    const float margin = 8;
    float cell = view->font.cell_width;
    float line_height = view->font.line_height;
    float room = (view->width - 2 * (across + margin)) / cell;
    size_t limit = room < 1 ? 1 : room > COLUMN_LIMIT ? COLUMN_LIMIT : (size_t)room;
    float above = anchor.y - margin;
    float below = view->height - margin - anchor.y - anchor.height;
    size_t length = strlen(text);

    while (length > 0 && (text[length - 1] == '\n' || text[length - 1] == ' ')) {
        length--;
    }

    TextRow rows[ROW_LIMIT];
    size_t count = 0;
    size_t widest = 0;

    for (size_t start = 0; start < length && count < ROW_LIMIT; start = rows[count++].next) {
        rows[count] = next_row(text, length, start, limit);
        widest = rows[count].columns > widest ? rows[count].columns : widest;
    }

    bool under = below >= (float)count * line_height + 2 * down || below >= above;
    float space = ((under ? below : above) - 2 * down) / line_height;
    size_t fitting = space < 1 ? 1 : (size_t)space;
    bool cut = count > fitting || (count > 0 && rows[count - 1].next < length);
    count = count > fitting ? fitting : count;

    if (count == 0) {
        return;
    }

    float width = (float)widest * cell + 2 * across;
    float height = (float)count * line_height + 2 * down;
    float left = fmaxf(margin, fminf(anchor.x - across, view->width - margin - width));
    left = view_snap(view, (double)left);
    float top = view_snap(view, (double)(under ? anchor.y + anchor.height + 2 : anchor.y - height - 2));
    frame_rectangle(frame, left - 1, top - 1, width + 2, height + 2, theme->border);
    frame_rectangle(frame, left, top, width, height, theme->raised);

    for (size_t i = 0; i < count; i++) {
        float y = top + down + (float)i * line_height;
        size_t column = 0;

        if (cut && i == count - 1) {
            frame_character(frame, left + across, y, cell, line_height, theme->muted, "\xE2\x80\xA6", 3);
            break;
        }

        for (size_t j = rows[i].start; j < rows[i].end;) {
            size_t size = unicode_cluster(text + j, length - j);
            size_t columns = walk_columns(text + j, size, column, TAB_WIDTH);

            if ((unsigned char)text[j] > ' ') {
                float x = view_snap(view, (double)(left + across) + (double)column * (double)cell);
                frame_character(frame, x, y, (float)columns * cell, line_height, theme->text, text + j, size);
            }

            column += columns;
            j += size;
        }
    }
}
