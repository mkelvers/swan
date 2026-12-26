#include "draw.h"

#include "scroll.h"
#include "text/allocate.h"
#include "text/unicode.h"
#include "text/walk.h"
#include "words.h"

#include <math.h>
#include <string.h>

typedef struct {
    Frame *frame;
    const View *view;
    const Theme *theme;
    const Editor *editor;
    Syntax *syntax;
    float left;
    float start;
    float end;
} Row;

static float column_x(const Row *row, size_t column) {
    return view_snap(row->view, (double)row->left + (double)column * (double)row->view->font.cell_width);
}

static void draw_cluster(const Row *row, float y, size_t column, size_t columns, const char *cluster, size_t size,
                         Kind kind) {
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
                    replaced ? row->theme->muted : row->theme->kinds[kind], cluster, size);
}

static size_t draw_composition(const Row *row, float y, size_t column) {
    const Composition *composition = &row->editor->composition;
    size_t start = column;

    for (size_t i = 0; i < composition->length;) {
        size_t size = unicode_cluster(composition->text + i, composition->length - i);
        size_t columns = walk_columns(composition->text + i, size, column, row->editor->tab_width);
        draw_cluster(row, y, column, columns, composition->text + i, size, KIND_TEXT);
        column += columns;
        i += size;
    }

    float x = column_x(row, start);
    frame_rectangle(row->frame, x, y + row->view->font.line_height - 2, column_x(row, column) - x, 1, row->theme->text);

    return column;
}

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
        draw_cluster(row, y, place.column, columns, cluster, size, syntax_kind_at(row->syntax, place.offset));
        place.offset += size;
        place.column += columns;
    }

    return place.column;
}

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

static uint32_t severity_color(const Theme *theme, Severity severity) {
    return severity == PROBLEM_ERROR ? theme->danger : severity == PROBLEM_WARNING ? theme->warning : theme->muted;
}

static void draw_wave(const Row *row, size_t line, float y, const Problem *problem) {
    const Buffer *buffer = row->editor->buffer;
    size_t line_start = buffer_line_start(buffer, line);
    size_t line_end = buffer_line_end(buffer, line);
    size_t start = problem->start > line_start ? problem->start : line_start;
    size_t end = problem->end < line_end ? problem->end : line_end;

    // What goes on over several lines isn't underlined where a line has no text.
    if (end < start || (end == start && problem->start < line_start)) {
        return;
    }

    size_t from = walk_to_offset(buffer, line, start, row->editor->tab_width).column;
    size_t to = walk_to_offset(buffer, line, end, row->editor->tab_width).column;
    float left = fmaxf(column_x(row, from), row->start);
    float right = fminf(column_x(row, to > from ? to : from + 1), row->end);
    float step = 1 / row->view->scale;
    float bottom = y + row->view->font.line_height - 1;
    uint32_t color = severity_color(row->theme, problem->severity);

    for (float x = left; x < right; x += step) {
        float phase = fmodf(x - column_x(row, 0) + 4096, 4);
        float height = phase < 2 ? phase : 4 - phase;
        frame_rectangle(row->frame, x, view_snap(row->view, (double)(bottom - 1 - height)), step, 1, color);
    }
}

static void draw_problems(const Row *row, size_t first, size_t last, DrawOptions options) {
    const Buffer *buffer = row->editor->buffer;
    size_t top = buffer_line_start(buffer, first);
    size_t bottom = buffer_line_end(buffer, last);

    // Where they overlap, the worst one has to stay visible.
    for (int severity = PROBLEM_HINT; severity >= PROBLEM_ERROR; severity--) {
        for (size_t i = 0; i < options.problem_count && options.problems[i].start <= bottom; i++) {
            const Problem *problem = &options.problems[i];

            if ((int)problem->severity != severity || problem->end < top) {
                continue;
            }

            size_t line = problem->start > top ? buffer_line_at(buffer, problem->start) : first;
            size_t end = problem->end < bottom ? buffer_line_at(buffer, problem->end) : last;

            for (; line <= end; line++) {
                draw_wave(row, line, view_line_top(row->view, line), problem);
            }
        }
    }
}

// The worst problem that starts on a line.
static const Problem *problem_on(const Buffer *buffer, size_t line, DrawOptions options) {
    size_t start = buffer_line_start(buffer, line);
    size_t end = buffer_line_end(buffer, line);
    size_t low = 0;
    size_t high = options.problem_count;
    const Problem *worst = NULL;

    while (low < high) {
        size_t middle = (low + high) / 2;

        if (options.problems[middle].start < start) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    for (; low < options.problem_count && options.problems[low].start <= end; low++) {
        const Problem *problem = &options.problems[low];
        worst = !worst || problem->severity < worst->severity ? problem : worst;
    }

    return worst;
}

static void draw_message(const Row *row, float y, size_t column, const Problem *problem) {
    enum { GAP = 3, SHORTEST = 12 };
    float cell = row->view->font.cell_width;
    float left = column_x(row, column + GAP);
    float room = row->end - SCROLLBAR_WIDTH - left;
    size_t limit = room > 0 ? (size_t)(room / cell) : 0;
    size_t length = strcspn(problem->message, "\n");

    if (left < row->start || limit < SHORTEST) {
        return;
    }

    column += GAP;
    limit += column;
    uint32_t color = severity_color(row->theme, problem->severity);

    for (size_t i = 0; i < length;) {
        const char *cluster = problem->message + i;
        size_t size = unicode_cluster(cluster, length - i);
        size_t columns = walk_columns(cluster, size, column, row->editor->tab_width);
        bool cut = column + columns + (i + size < length) > limit;
        float width = cell * (float)(cut ? 1 : columns);

        if (cut || (unsigned char)*cluster > ' ') {
            frame_character(row->frame, column_x(row, column), y, width, row->view->font.line_height, color,
                            cut ? "\xE2\x80\xA6" : cluster, cut ? 3 : size);
        }

        if (cut) {
            break;
        }

        column += columns;
        i += size;
    }
}

static void draw_line_number(const Row *row, size_t line, float y, float text_left, uint32_t color) {
    const FontSize *font = &row->view->font;
    float x = text_left - 2 * font->cell_width;
    size_t number = line + 1;

    for (; number > 0; number /= 10) {
        char digit = (char)('0' + number % 10);
        x -= font->cell_width;
        frame_character(row->frame, view_snap(row->view, (double)x), y, font->cell_width, font->line_height,
                        color, &digit, 1);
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
    Row row = {frame, view, theme, editor, options.syntax, text_left - (float)view->scroll_x, text_left, view->width};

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

    for (size_t i = 0; i < options.mark_count; i++) {
        Match mark = options.marks[i];
        size_t line = buffer_line_at(buffer, mark.start);

        if (line >= first && line <= last) {
            draw_range(&row, line, view_line_top(view, line), mark.start, mark.end, theme->selection);
        }
    }

    const Problem *message = options.message_visible && !selecting ? problem_on(buffer, current, options) : NULL;

    for (size_t line = first; line <= last; line++) {
        float y = view_line_top(view, line);

        if (selecting) {
            draw_range(&row, line, y, selection_start(selection), selection_end(selection), theme->selection);
        }

        size_t reached = draw_text(&row, line, y);

        if (message && line == current) {
            draw_message(&row, y, reached, message);
        }

        size_t length = buffer_line_end(buffer, line) - buffer_line_start(buffer, line);
        view->widest = reached > view->widest ? reached : view->widest;
        view->widest = length > view->widest ? length : view->widest;
    }

    draw_problems(&row, first, last, options);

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
        const Problem *problem = problem_on(buffer, line, options);
        uint32_t color = line == current ? theme->text : theme->muted;
        color = problem && problem->severity <= PROBLEM_WARNING ? severity_color(theme, problem->severity) : color;
        draw_line_number(&row, line, view_line_top(view, line), text_left, color);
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

static View field_view(const View *view, const Editor *field, Box text) {
    View inner = *view;
    inner.scroll_y = 0;
    inner.widest = 0;

    // Keep the cursor in sight when the text is wider than the field.
    size_t column = walk_to_offset(field->buffer, 0, field->selections[0].head, field->tab_width).column;
    float room = text.width - view->font.cell_width;
    float cursor = (float)column * view->font.cell_width;
    inner.scroll_x = cursor > room ? (double)(cursor - room) : 0;

    return inner;
}

size_t field_offset(const View *view, const Editor *field, Box text, float x) {
    View inner = field_view(view, field, text);

    return view_offset_at(&inner, field, x - text.x + view_text_left(&inner, field), VIEW_TOP + 1);
}

Box field_cursor(const View *view, const Editor *field, Box text) {
    View inner = field_view(view, field, text);
    Box cursor = view_cursor(&inner, field);
    cursor.x += text.x - view_text_left(&inner, field);
    cursor.y = text.y;

    return cursor;
}

static void draw_field(Frame *frame, const View *view, const Editor *field, const Theme *theme, Box text,
                       const char *hint, bool cursor_visible) {
    View inner = field_view(view, field, text);
    const Selection *selection = &field->selections[0];
    float cell = view->font.cell_width;
    Row row = {frame, &inner, theme, field, NULL, text.x - (float)inner.scroll_x, text.x, text.x + text.width};

    if (selection->anchor != selection->head) {
        draw_range(&row, 0, text.y, selection_start(selection), selection_end(selection), theme->selection);
    }

    if (buffer_length(field->buffer) == 0 && field->composition.length == 0) {
        for (size_t i = 0; hint[i]; i++) {
            frame_character(frame, column_x(&row, i), text.y, cell, view->font.line_height, theme->muted, hint + i, 1);
        }
    }

    draw_text(&row, 0, text.y);

    if (cursor_visible) {
        size_t column = walk_to_offset(field->buffer, 0, selection->head, field->tab_width).column;
        const Composition *composition = &field->composition;

        for (size_t i = 0; i < composition->cursor;) {
            size_t size = unicode_cluster(composition->text + i, composition->length - i);
            column += walk_columns(composition->text + i, size, column, field->tab_width);
            i += size;
        }

        frame_rectangle(frame, column_x(&row, column) - 1, text.y, 2, view->font.line_height, theme->accent);
    }
}

Box find_text_box(const View *view) {
    Box box = find_bar_box(view);
    float label = (float)sizeof missing_label * view->font.cell_width;

    return (Box){box.x + 12, box.y + 8, box.width - 24 - label, view->font.line_height};
}

void draw_find_bar(Frame *frame, const View *view, const Editor *field, const Theme *theme, FindBarState state) {
    Box box = find_bar_box(view);
    float cell = view->font.cell_width;
    float y = box.y + 8;
    float label_left = box.x + box.width - 12 - (float)(sizeof missing_label - 1) * cell;
    uint32_t edge = state.focused ? theme->accent : theme->border;
    frame_rectangle(frame, box.x - 1, box.y - 1, box.width + 2, box.height + 2, edge);
    frame_rectangle(frame, box.x, box.y, box.width, box.height, theme->raised);
    draw_field(frame, view, field, theme, find_text_box(view), "Find", state.focused && state.cursor_visible);

    for (size_t i = 0; state.missing && i < sizeof missing_label - 1; i++) {
        frame_character(frame, view_snap(view, (double)(label_left + (float)i * cell)), y, cell,
                        view->font.line_height, theme->danger, missing_label + i, 1);
    }
}

// Three times as wide as the swan on the start view, which is in the middle of the window too.
#define PANEL_WIDTH 585
#define PANEL_MARGIN 24
#define PANEL_PADDING 16
#define ROW_PADDING 8

static float field_height(const View *view) {
    return view->font.line_height + 2 * PANEL_PADDING;
}

static float row_height(const View *view) {
    return view->font.line_height + 2 * ROW_PADDING;
}

Box panel_box(const View *view, size_t rows) {
    float width = fmaxf(fminf(PANEL_WIDTH, view->width - 2 * PANEL_MARGIN), 2 * PANEL_PADDING);
    float left = view_snap(view, (double)((view->width - width) / 2));

    return (Box){left, PANEL_MARGIN, width, field_height(view) + (float)rows * row_height(view)};
}

size_t panel_row_limit(const View *view) {
    float rows = (view->height - panel_box(view, 0).height - 2 * PANEL_MARGIN) / row_height(view);

    return rows < 1 ? 1 : rows > PANEL_ROW_LIMIT ? PANEL_ROW_LIMIT : (size_t)rows;
}

size_t panel_row_at(const View *view, float y) {
    float row = (y - PANEL_MARGIN - field_height(view)) / row_height(view);

    return row < 0 ? 0 : (size_t)row;
}

Box panel_text_box(const View *view) {
    Box box = panel_box(view, 0);

    return (Box){box.x + PANEL_PADDING, box.y + PANEL_PADDING, box.width - 2 * PANEL_PADDING,
                 view->font.line_height};
}

void draw_panel(Frame *frame, const View *view, const Editor *field, const Theme *theme, PanelRows rows,
                bool cursor_visible) {
    Box box = panel_box(view, rows.count);
    Box text = panel_text_box(view);
    size_t room = (size_t)(text.width / view->font.cell_width);
    frame_rectangle(frame, box.x, box.y, box.width, box.height, theme->raised);
    draw_field(frame, view, field, theme, text, "Execute a command", cursor_visible);

    for (size_t i = 0; i < rows.count; i++) {
        float y = box.y + field_height(view) + (float)i * row_height(view);

        if (i == rows.selected) {
            uint32_t faint = (theme->border & 0xFFFFFF00) | 0x80;
            frame_rectangle(frame, box.x, y, box.width, row_height(view), faint);
        }

        draw_words(frame, view, text.x, y + ROW_PADDING, rows.names[i], room, theme->text);
    }
}

float source_header_height(const View *view) {
    return ceilf(view->font.line_height) + 11;
}

void draw_source_header(Frame *frame, const View *view, const Theme *theme, const char *path,
                        const char *label, bool focused) {
    size_t label_length = strlen(label);
    const float across = 12;
    const float y = 5;
    float cell = view->font.cell_width;
    float height = source_header_height(view);
    float label_left = view->width - across - (float)label_length * cell;
    float columns = (label_left - across) / cell - 2;
    size_t room = columns > 0 ? (size_t)columns : 0;
    const char *slash = strrchr(path, '/');
    const char *name = slash ? slash + 1 : path;
    frame_rectangle(frame, 0, 0, view->width, height, theme->raised);
    frame_rectangle(frame, 0, height - 1, view->width, 1, theme->border);
    size_t used = draw_words(frame, view, across, y, name, room, focused ? theme->text : theme->muted) + 2;
    draw_words(frame, view, label_left, y, label, label_length, theme->muted);

    if (slash > path && used < room) {
        size_t length = (size_t)(slash - path);
        char *folder = allocate(length + 1);
        memcpy(folder, path, length);
        folder[length] = 0;
        draw_words(frame, view, across + (float)used * cell, y, folder, room - used, theme->muted);
        free(folder);
    }
}
