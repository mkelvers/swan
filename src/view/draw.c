#include "draw.h"

#include "editor/find.h"
#include "scroll.h"
#include "text/unicode.h"
#include "text/walk.h"

#include <math.h>
#include <string.h>

typedef struct {
    Frame *frame;
    const View *view;
    const Theme *theme;
    const Editor *editor;
    float left;  // Where column zero is, after scrolling.
    float start; // Visible area.
    float end;
} Row;

static float column_x(const Row *row, size_t column) {
    return view_snap(row->view, (double)row->left + (double)column * (double)row->view->font.cell_width);
}

// Control characters would be invisible, so each shows as its own small picture.
static void draw_cluster(const Row *row, float y, size_t column, size_t columns, const char *cluster, size_t size) {
    unsigned char byte = (unsigned char)cluster[0];
    char picture[3] = {'\xE2', '\x90', (char)(0x80 + byte)};
    size_t decoded;

    if (byte == ' ' || byte == '\t') {
        return;
    }

    if (byte < 0x20) {
        cluster = picture;
        size = sizeof picture;
    } else if (byte >= 0x80 && size == 1 && unicode_decode(cluster, size, &decoded) == REPLACEMENT_CHARACTER) {
        cluster = "\xEF\xBF\xBD";
        size = 3;
    }

    const FontSize *font = &row->view->font;
    float width = (float)columns * font->cell_width;
    bool replaced = cluster == picture || (size == 3 && memcmp(cluster, "\xEF\xBF\xBD", 3) == 0);
    frame_character(row->frame, column_x(row, column), y, width, font->line_height,
                    replaced ? row->theme->muted : row->theme->text, cluster, size);
}

static size_t draw_composition(const Row *row, float y, size_t column) {
    const Composition *composition = &row->editor->composition;
    size_t start = column;

    for (size_t i = 0; i < composition->length;) {
        size_t size = unicode_cluster(composition->text + i, composition->length - i);
        size_t columns = walk_columns(composition->text + i, size, column, row->editor->tab_width);
        draw_cluster(row, y, column, columns, composition->text + i, size);
        column += columns;
        i += size;
    }

    float x = column_x(row, start);
    frame_rectangle(row->frame, x, y + row->view->font.line_height - 2, column_x(row, column) - x, 1, row->theme->text);

    return column;
}

// Draws one line's text and returns how many columns it reached.
static size_t draw_text(const Row *row, size_t line, float y) {
    const Buffer *buffer = row->editor->buffer;
    size_t head = row->editor->selections[0].head;
    size_t end = buffer_line_end(buffer, line);
    float cell = row->view->font.cell_width;
    size_t first = row->start > row->left ? (size_t)((row->start - row->left) / cell) : 0;
    bool composing = row->editor->composition.length > 0 && buffer_line_at(buffer, head) == line;
    Place place = walk_to_column(buffer, line, composing ? 0 : first, row->editor->tab_width);

    while (place.offset <= end && column_x(row, place.column) < row->end) {
        if (composing && place.offset == head) {
            place.column = draw_composition(row, y, place.column);
            composing = false;
        }

        if (place.offset == end) {
            break;
        }

        char cluster[CLUSTER_LIMIT];
        size_t size = walk_cluster(buffer, place.offset, cluster);
        size_t columns = walk_columns(cluster, size, place.column, row->editor->tab_width);
        draw_cluster(row, y, place.column, columns, cluster, size);
        place.offset += size;
        place.column += columns;
    }

    return place.column;
}

// Fills the part of [start, end) that lies on `line`.
static void draw_range(const Row *row, size_t line, float y, size_t start, size_t end, uint32_t color) {
    const Buffer *buffer = row->editor->buffer;
    size_t line_start = buffer_line_start(buffer, line);
    size_t line_end = buffer_line_end(buffer, line);
    bool continues = end > line_end && line + 1 < buffer_line_count(buffer);

    if (end <= line_start || start > line_end || (start == line_end && !continues)) {
        return;
    }

    int tab_width = row->editor->tab_width;
    size_t from = start > line_start ? walk_to_offset(buffer, line, start, tab_width).column : 0;
    size_t to = walk_to_offset(buffer, line, end < line_end ? end : line_end, tab_width).column + continues;
    float x = fmaxf(column_x(row, from), row->start);
    float right = fminf(column_x(row, to), row->end);

    if (right > x) {
        frame_rectangle(row->frame, x, y, right - x, row->view->font.line_height, color);
    }
}

static void draw_line_number(const Row *row, size_t line, float y, float text_left, bool current) {
    const FontSize *font = &row->view->font;
    float x = text_left - 2 * font->cell_width;
    size_t number = line + 1;

    for (; number > 0; number /= 10) {
        char digit = (char)('0' + number % 10);
        x -= font->cell_width;
        frame_character(row->frame, view_snap(row->view, (double)x), y, font->cell_width, font->line_height,
                        current ? row->theme->text : row->theme->muted, &digit, 1);
    }
}

static void draw_matches(const Row *row, size_t first, size_t last, DrawOptions options) {
    const Buffer *buffer = row->editor->buffer;
    size_t offset = buffer_line_start(buffer, first);
    size_t limit = buffer_line_end(buffer, last);

    // A screen of very long lines could hold far more than anyone can see.
    limit = limit - offset > 1024 * 1024 ? offset + 1024 * 1024 : limit;
    Match match;

    for (int i = 0; i < 2000 && find_first(buffer, options.query, options.query_length, offset, limit, &match); i++) {
        size_t line = buffer_line_at(buffer, match.start);
        draw_range(row, line, view_line_top(row->view, line), match.start, match.end, row->theme->match);
        offset = match.end;
    }
}

void draw_editor(Frame *frame, View *view, const Editor *editor, const Theme *theme, DrawOptions options) {
    const Buffer *buffer = editor->buffer;
    const Selection *selection = &editor->selections[0];
    float text_left = view_text_left(view, editor);
    float line_height = view->font.line_height;
    Row row = {frame, view, theme, editor, text_left - (float)view->scroll_x, text_left, view->width};

    double top = fmax(0, view->scroll_y - (double)VIEW_TOP);
    size_t last_line = buffer_line_count(buffer) - 1;
    size_t first = (size_t)(top / (double)line_height);
    size_t last = first + (size_t)(view->height / line_height) + 1;
    first = first > last_line ? last_line : first;
    last = last > last_line ? last_line : last;

    size_t current = buffer_line_at(buffer, selection->head);
    bool selecting = selection->anchor != selection->head;

    if (current >= first && current <= last && !selecting) {
        frame_rectangle(frame, 0, view_line_top(view, current), view->width, line_height, theme->current_line);
    }

    draw_matches(&row, first, last, options);

    for (size_t line = first; line <= last; line++) {
        float y = view_line_top(view, line);

        if (selecting) {
            draw_range(&row, line, y, selection_start(selection), selection_end(selection), theme->selection);
        }

        size_t reached = draw_text(&row, line, y);
        size_t length = buffer_line_end(buffer, line) - buffer_line_start(buffer, line);
        view->widest = reached > view->widest ? reached : view->widest;
        view->widest = length > view->widest ? length : view->widest;
    }

    // Text scrolled sideways must not show under the line numbers.
    frame_rectangle(frame, 0, 0, text_left - 2, view->height, theme->background);

    if (options.cursor_visible) {
        Box cursor = view_cursor(view, editor);
        bool visible = cursor.x >= text_left - 1 && cursor.y + cursor.height > 0 && cursor.y < view->height;

        if (visible) {
            frame_rectangle(frame, cursor.x - 1, cursor.y, cursor.width, cursor.height, theme->accent);
        }
    }

    for (size_t line = first; line <= last; line++) {
        draw_line_number(&row, line, view_line_top(view, line), text_left, line == current);
    }

    Box handle = scroll_handle(view, editor);

    if (handle.height > 0) {
        frame_rectangle(frame, handle.x + 4, handle.y + 2, handle.width - 6, handle.height - 4, theme->scrollbar);
    }
}

Box find_bar_box(const View *view) {
    float width = fminf(380, view->width - 32);

    return (Box){view_snap(view, (double)(view->width - width - 20)), 8, width, view->font.line_height + 16};
}

static const char missing_label[] = "No results";

View find_bar_view(const View *view, const Editor *field) {
    Box box = find_bar_box(view);
    View inner = *view;
    inner.scroll_x = 0;
    inner.scroll_y = 0;
    inner.widest = 0;
    float label = (float)sizeof missing_label * view->font.cell_width;

    // Keep the cursor in sight when the query is wider than the field.
    size_t column = walk_to_offset(field->buffer, 0, field->selections[0].head, field->tab_width).column;
    float room = box.width - 24 - label - view->font.cell_width;
    float cursor = (float)column * view->font.cell_width;
    inner.scroll_x = cursor > room ? (double)(cursor - room) : 0;

    return inner;
}

void draw_find_bar(Frame *frame, const View *view, const Editor *field, const Theme *theme, FindBarState state) {
    Box box = find_bar_box(view);
    View inner = find_bar_view(view, field);
    const Selection *selection = &field->selections[0];
    float cell = view->font.cell_width;
    float left = box.x + 12;
    float y = box.y + 8;
    float label_left = box.x + box.width - 12 - (float)(sizeof missing_label - 1) * cell;
    uint32_t edge = state.focused ? theme->accent : theme->border;
    frame_rectangle(frame, box.x - 1, box.y - 1, box.width + 2, box.height + 2, edge);
    frame_rectangle(frame, box.x, box.y, box.width, box.height, theme->raised);

    Row row = {frame, &inner, theme, field, left - (float)inner.scroll_x, left, label_left - cell};

    if (selection->anchor != selection->head) {
        draw_range(&row, 0, y, selection_start(selection), selection_end(selection), theme->selection);
    }

    if (buffer_length(field->buffer) == 0 && field->composition.length == 0) {
        static const char hint[] = "Find";

        for (size_t i = 0; i < sizeof hint - 1; i++) {
            frame_character(frame, column_x(&row, i), y, cell, view->font.line_height, theme->muted, hint + i, 1);
        }
    }

    draw_text(&row, 0, y);

    if (state.focused && state.cursor_visible) {
        size_t column = walk_to_offset(field->buffer, 0, selection->head, field->tab_width).column;
        const Composition *composition = &field->composition;

        for (size_t i = 0; i < composition->cursor;) {
            size_t size = unicode_cluster(composition->text + i, composition->length - i);
            column += walk_columns(composition->text + i, size, column, field->tab_width);
            i += size;
        }

        frame_rectangle(frame, column_x(&row, column) - 1, y, 2, view->font.line_height, theme->accent);
    }

    for (size_t i = 0; state.missing && i < sizeof missing_label - 1; i++) {
        frame_character(frame, view_snap(view, (double)(label_left + (float)i * cell)), y, cell,
                        view->font.line_height, theme->danger, missing_label + i, 1);
    }
}
