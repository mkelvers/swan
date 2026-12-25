#include "suggestion_list.h"

#include "text/unicode.h"
#include "text/walk.h"

#include <math.h>
#include <string.h>

enum { ROW_LIMIT = 10, COLUMN_LIMIT = 72, DETAIL_LIMIT = 24, GAP = 2 };

static const float across = 8;
static const float down = 4;

static size_t columns_of(const char *text, size_t limit) {
    size_t columns = 0;
    size_t length = strlen(text);

    for (size_t i = 0; i < length && columns < limit;) {
        size_t size = unicode_cluster(text + i, length - i);
        columns += walk_columns(text + i, size, columns, 1);
        i += size;
    }

    return columns < limit ? columns : limit;
}

static float room_below(const View *view, Box anchor) {
    return view->height - anchor.y - anchor.height - 3;
}

static float room_above(Box anchor) {
    return anchor.y - 3;
}

size_t suggestion_rows(const View *view, Box anchor) {
    float room = fmaxf(room_below(view, anchor), room_above(anchor));
    float rows = (room - 2 * down) / view->font.line_height;

    return rows < 1 ? 1 : rows > ROW_LIMIT ? ROW_LIMIT : (size_t)rows;
}

Box suggestion_box(const View *view, Box anchor, const Suggestion *suggestions, const SuggestionList *list) {
    size_t widest = 0;

    // Counting all of them keeps the width the same while scrolling.
    for (size_t i = 0; i < list->count; i++) {
        const Suggestion *suggestion = &suggestions[list->shown[i]];
        size_t columns = columns_of(suggestion->label, COLUMN_LIMIT);
        columns += suggestion->detail ? GAP + columns_of(suggestion->detail, DETAIL_LIMIT) : 0;
        widest = columns > widest ? columns : widest;
    }

    widest = widest > COLUMN_LIMIT ? COLUMN_LIMIT : widest;
    float bar = list->count > list->rows ? across : 0;
    float width = fminf(ceilf((float)widest * view->font.cell_width) + 2 * across + bar, view->width - 2 * across);
    float height = (float)list->rows * view->font.line_height + 2 * down;
    float below = room_below(view, anchor);
    bool under = below >= height || below >= room_above(anchor);
    float left = fmaxf(across, fminf(anchor.x - across, view->width - across - width));
    float top = under ? anchor.y + anchor.height + 2 : anchor.y - height - 2;

    return (Box){view_snap(view, (double)left), view_snap(view, (double)top), view_snap(view, (double)width), height};
}

size_t suggestion_at(const View *view, Box box, const SuggestionList *list, float y) {
    float row = floorf((y - box.y - down) / view->font.line_height);
    size_t last = list->rows - 1;

    return list->top + (row < 0 ? 0 : row > (float)last ? last : (size_t)row);
}

static void draw_words(Frame *frame, const View *view, float x, float y, const char *text, size_t limit, uint32_t color) {
    size_t length = strlen(text);
    size_t column = 0;

    for (size_t i = 0; i < length;) {
        size_t size = unicode_cluster(text + i, length - i);
        size_t columns = walk_columns(text + i, size, column, 1);
        bool cut = column + columns + (i + size < length) > limit;
        float left = view_snap(view, (double)x + (double)column * (double)view->font.cell_width);

        if (cut) {
            if (column < limit) {
                frame_character(frame, left, y, view->font.cell_width, view->font.line_height, color, "\xE2\x80\xA6", 3);
            }

            return;
        }

        if ((unsigned char)text[i] > ' ') {
            frame_character(frame, left, y, (float)columns * view->font.cell_width, view->font.line_height, color,
                            text + i, size);
        }

        column += columns;
        i += size;
    }
}

void draw_suggestions(Frame *frame, const View *view, const Theme *theme, Box box, const Suggestion *suggestions,
                      const SuggestionList *list) {
    float cell = view->font.cell_width;
    float line_height = view->font.line_height;
    bool bar = list->count > list->rows;
    float inside = box.width - 2 * across - (bar ? across : 0);
    size_t room = inside < cell ? 0 : (size_t)(inside / cell + 0.01f);
    frame_rectangle(frame, box.x - 1, box.y - 1, box.width + 2, box.height + 2, theme->border);
    frame_rectangle(frame, box.x, box.y, box.width, box.height, theme->raised);

    for (size_t i = 0; i < list->rows; i++) {
        const Suggestion *suggestion = &suggestions[list->shown[list->top + i]];
        float y = box.y + down + (float)i * line_height;

        if (list->top + i == list->selected) {
            frame_rectangle(frame, box.x, y, box.width, line_height, theme->selection);
        }

        size_t label = columns_of(suggestion->label, room);
        size_t free_room = room > label + GAP ? room - label - GAP : 0;
        size_t detail = suggestion->detail ? columns_of(suggestion->detail, DETAIL_LIMIT) : 0;
        draw_words(frame, view, box.x + across, y, suggestion->label, room, theme->kinds[suggestion->kind]);

        // A type that is cut short says little, so it is left out instead.
        if (detail > 0 && detail <= free_room) {
            float x = box.x + across + (float)(room - detail) * cell;
            draw_words(frame, view, x, y, suggestion->detail, DETAIL_LIMIT, theme->muted);
        }
    }

    if (bar) {
        float track = box.height - 2 * down;
        float height = track * (float)list->rows / (float)list->count;
        float y = box.y + down + track * (float)list->top / (float)list->count;
        frame_rectangle(frame, box.x + box.width - 5, view_snap(view, (double)y), 3, view_snap(view, (double)height),
                        theme->scrollbar);
    }
}
