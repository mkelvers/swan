#include "popup.h"

#include "editor/text/allocate.h"
#include "editor/text/unicode.h"
#include "editor/text/walk.h"

#include <math.h>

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

static Layout lay_out(const View *view, Box anchor, const Note *note) {
    const char *text = note->text;
    const float margin = 8;
    float cell = view->font.cell_width;
    float line_height = view->font.line_height;
    float room = (view->width - 2 * (across + margin)) / cell;
    size_t limit = room < 1 ? 1 : room > COLUMN_LIMIT ? COLUMN_LIMIT : (size_t)room;
    size_t length = note->length;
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

Box popup_box(const View *view, Box anchor, const Note *note, size_t *limit) {
    Layout layout = lay_out(view, anchor, note);
    *limit = layout.count - layout.visible;
    free(layout.rows);

    return layout.box;
}

size_t popup_offset_at(const View *view, Box anchor, const Note *note, size_t top, float x, float y) {
    Layout layout = lay_out(view, anchor, note);
    float line = floorf((y - layout.box.y - down) / view->font.line_height);
    float target = (x - layout.box.x - across) / view->font.cell_width;
    size_t visible = line < 0 ? 0 : (size_t)line;
    size_t offset = 0;

    if (layout.count > 0) {
        TextRow row = layout.rows[top + (visible < layout.visible ? visible : layout.visible - 1)];
        size_t column = 0;
        offset = row.start;

        while (offset < row.end) {
            size_t size = unicode_cluster(note->text + offset, row.end - offset);
            size_t columns = walk_columns(note->text + offset, size, column, TAB_WIDTH);

            if (target < (float)column + (float)columns / 2) {
                break;
            }

            column += columns;
            offset += size;
        }
    }

    free(layout.rows);

    return offset;
}

static bool has_look(const Note *note, size_t offset, unsigned look) {
    return offset < note->length && note->looks[offset] & look;
}

typedef struct {
    Frame *frame;
    const View *view;
    const Theme *theme;
    const Note *note;
    Box box;
} Popup;

static float column_x(const Popup *popup, size_t column) {
    double cell = (double)popup->view->font.cell_width;

    return view_snap(popup->view, (double)(popup->box.x + across) + (double)column * cell);
}

static void draw_framed(const Popup *popup, Box box) {
    frame_rectangle(popup->frame, box.x - 1, box.y - 1, box.width + 2, box.height + 2, popup->theme->border);
    frame_rectangle(popup->frame, box.x, box.y, box.width, box.height, popup->theme->background);
}

// Reaches into the empty lines around it, so that the code needs no room of its own.
static void draw_block(const Popup *popup, const Layout *layout, size_t first, size_t count, float y) {
    const float beside = 6;
    const float above = 4;
    bool begins = first == 0 || !has_look(popup->note, layout->rows[first - 1].start, LOOK_BLOCK);
    bool ends = first + count == layout->count || !has_look(popup->note, layout->rows[first + count].start, LOOK_BLOCK);
    float top = begins ? above : 0;
    float bottom = ends ? above : 0;
    draw_framed(popup, (Box){popup->box.x + across - beside, y - top, popup->box.width - 2 * (across - beside),
                             (float)count * popup->view->font.line_height + top + bottom});
}

static void draw_blocks(const Popup *popup, const Layout *layout, size_t top) {
    for (size_t i = 0; i < layout->visible;) {
        size_t count = 0;

        while (i + count < layout->visible && has_look(popup->note, layout->rows[top + i + count].start, LOOK_BLOCK)) {
            count++;
        }

        if (count > 0) {
            draw_block(popup, layout, top + i, count,
                       popup->box.y + down + (float)i * popup->view->font.line_height);
        }

        i += count + (count == 0);
    }
}

// Finds the next part of the row whose bytes are alike, and where it is.
static bool next_part(const Popup *popup, TextRow row, unsigned look, size_t *offset, size_t *column, size_t *start,
                      size_t *columns) {
    bool found = false;

    while (*offset < row.end) {
        bool wanted = has_look(popup->note, *offset, look);

        if (found && !wanted) {
            return true;
        }

        if (wanted && !found) {
            found = true;
            *start = *column;
            *columns = 0;
        }

        size_t size = unicode_cluster(popup->note->text + *offset, row.end - *offset);
        size_t width = walk_columns(popup->note->text + *offset, size, *column, TAB_WIDTH);
        *columns += width;
        *column += width;
        *offset += size;
    }

    return found;
}

static void draw_boxes(const Popup *popup, TextRow row, float y) {
    const float beside = 2;
    size_t offset = row.start;
    size_t column = 0;
    size_t start = 0;
    size_t columns = 0;

    while (next_part(popup, row, LOOK_BOX, &offset, &column, &start, &columns)) {
        float left = column_x(popup, start);
        draw_framed(popup, (Box){left - beside, y + 2, column_x(popup, start + columns) - left + 2 * beside,
                                 popup->view->font.line_height - 4});
    }
}

static void draw_selection(const Popup *popup, TextRow row, float y, Match selected) {
    size_t column = 0;
    size_t start = 0;
    size_t end = 0;

    for (size_t i = row.start; i < row.end;) {
        size_t size = unicode_cluster(popup->note->text + i, row.end - i);
        size_t columns = walk_columns(popup->note->text + i, size, column, TAB_WIDTH);
        start = i < selected.start ? column + columns : start;
        end = i < selected.end ? column + columns : end;
        column += columns;
        i += size;
    }

    // A selected line break shows too.
    end += row.next > row.end && row.end >= selected.start && row.end < selected.end;

    if (end > start && selected.start < row.next) {
        float left = column_x(popup, start);
        frame_rectangle(popup->frame, left, y, column_x(popup, end) - left, popup->view->font.line_height,
                        popup->theme->selection);
    }
}

static void draw_row(const Popup *popup, TextRow row, float y) {
    const Note *note = popup->note;
    const FontSize *font = &popup->view->font;
    size_t column = 0;

    if (has_look(note, row.start, LOOK_RULE)) {
        frame_rectangle(popup->frame, popup->box.x, view_snap(popup->view, (double)(y + font->line_height / 2)),
                        popup->box.width, 1, popup->theme->border);
    }

    for (size_t i = row.start; i < row.end;) {
        size_t size = unicode_cluster(note->text + i, row.end - i);
        size_t columns = walk_columns(note->text + i, size, column, TAB_WIDTH);

        if ((unsigned char)note->text[i] > ' ') {
            uint32_t color = has_look(note, i, LOOK_MUTED) ? popup->theme->muted
                                                           : popup->theme->kinds[note_kind_at(note, i)];
            size_t first = popup->frame->count;
            frame_character(popup->frame, column_x(popup, column), y, (float)columns * font->cell_width,
                            font->line_height, color, note->text + i, size);

            if (has_look(note, i, LOOK_BOLD)) {
                frame_bold(popup->frame, first);
            }
        }

        column += columns;
        i += size;
    }
}

void draw_popup(Frame *frame, const View *view, const Theme *theme, Box anchor, const Note *note, size_t top,
                Match selected) {
    Layout layout = lay_out(view, anchor, note);
    Box box = layout.box;
    Popup popup = {frame, view, theme, note, box};
    float line_height = view->font.line_height;

    if (layout.count > 0) {
        frame_rectangle(frame, box.x - 1, box.y - 1, box.width + 2, box.height + 2, theme->border);
        frame_rectangle(frame, box.x, box.y, box.width, box.height, theme->raised);
    }

    top = top < layout.count - layout.visible ? top : layout.count - layout.visible;
    draw_blocks(&popup, &layout, top);

    for (size_t i = 0; i < layout.visible; i++) {
        TextRow row = layout.rows[top + i];
        float y = box.y + down + (float)i * line_height;
        draw_boxes(&popup, row, y);
        draw_selection(&popup, row, y, selected);
        draw_row(&popup, row, y);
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
