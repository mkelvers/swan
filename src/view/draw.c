#include "draw.h"

#include "editor/text/unicode.h"
#include "editor/text/walk.h"
#include "scroll.h"

#include <math.h>
#include <string.h>

typedef struct {
    Frame *frame;
    const View *view;
    const Theme *theme;
    const Editor *editor;
    Syntax *syntax;
    const ListedLine *lines;
    const Match *link;
    float left;
    float start;
    float end;
} Row;

static float column_x(const Row *row, size_t column) {
    return view_snap(row->view, (double)row->left + (double)column * (double)row->view->font.cell_width);
}

static size_t column_at(const Row *row, float x) {
    // A float is too coarse to divide in, far along a very long line.
    return x > row->left ? (size_t)(((double)x - (double)row->left) / (double)row->view->font.cell_width) : 0;
}

static void draw_cluster(const Row *row, float y, size_t column, size_t columns, const char *cluster, size_t size,
                         uint32_t color) {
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
                    replaced ? row->theme->muted : color, cluster, size);
}

static size_t draw_composition(const Row *row, float y, size_t column) {
    const Composition *composition = &row->editor->composition;
    size_t start = column;

    for (size_t i = 0; i < composition->length;) {
        size_t size = unicode_cluster(composition->text + i, composition->length - i);
        size_t columns = walk_columns(composition->text + i, size, column, row->editor->tab_width);
        draw_cluster(row, y, column, columns, composition->text + i, size, row->theme->kinds[KIND_TEXT]);
        column += columns;
        i += size;
    }

    float x = column_x(row, start);
    frame_rectangle(row->frame, x, y + row->view->font.line_height - 2, column_x(row, column) - x, 1, row->theme->text);

    return column;
}

static uint32_t state_color(const Theme *theme, LineState state) {
    switch (state) {
    case LINE_SAME:
        return theme->text;
    case LINE_ADDED:
        return theme->added;
    case LINE_CHANGED:
        return theme->changed;
    case LINE_REMOVED:
        return theme->danger;
    }

    return theme->text;
}

static uint32_t text_color(const Row *row, size_t line, size_t line_start, size_t offset) {
    if (row->link && offset >= row->link->start && offset < row->link->end) {
        return row->theme->link;
    }

    if (!row->lines) {
        return row->theme->kinds[syntax_kind_at(row->syntax, offset)];
    }

    const ListedLine *listed = &row->lines[line];
    size_t column = offset - line_start;

    if (column >= listed->muted && listed->name && listed->state != LINE_SAME) {
        return state_color(row->theme, listed->state);
    }

    return column < listed->muted ? row->theme->muted
                                  : row->theme->kinds[syntax_kind_at(listed->syntax, listed->start + column)];
}

static size_t draw_text(const Row *row, size_t line, float y) {
    const Buffer *buffer = row->editor->buffer;
    size_t head = row->editor->selections[0].head;
    size_t start = buffer_line_start(buffer, line);
    size_t end = buffer_line_end(buffer, line);
    bool composing = row->editor->composition.length > 0 && buffer_line_at(buffer, head) == line;
    Place place = walk_to_column(buffer, line, composing ? 0 : column_at(row, row->start), row->editor->tab_width);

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
        draw_cluster(row, y, place.column, columns, cluster, size, text_color(row, line, start, place.offset));
        place.offset += size;
        place.column += columns;
    }

    return place.column;
}

static void draw_columns(const Row *row, float y, size_t from, size_t to, uint32_t color) {
    float x = fmaxf(column_x(row, from), row->start);
    float right = fminf(column_x(row, to), row->end);

    if (right > x) {
        frame_rectangle(row->frame, x, y, right - x, row->view->font.line_height, color);
    }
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
    draw_columns(row, y, from, to, color);
}

static void draw_link_line(const Row *row, size_t first, size_t last) {
    const Buffer *buffer = row->editor->buffer;
    size_t line = buffer_line_at(buffer, row->link->start);

    if (line < first || line > last) {
        return;
    }

    size_t from = walk_to_offset(buffer, line, row->link->start, row->editor->tab_width).column;
    size_t to = walk_to_offset(buffer, line, row->link->end, row->editor->tab_width).column;
    float left = fmaxf(column_x(row, from), row->start);
    float right = fminf(column_x(row, to), row->end);

    if (right > left) {
        float y = view_line_top(row->view, line) + row->view->font.line_height - 2;
        frame_rectangle(row->frame, left, y, right - left, 1, row->theme->link);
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

// The part of a line in sight, with room for a wide character on both sides.
static Match visible_part(const Row *row, size_t line) {
    enum { ROOM = 2 };
    const Buffer *buffer = row->editor->buffer;
    int tab_width = row->editor->tab_width;
    size_t from = column_at(row, row->start);
    from = from > ROOM ? from - ROOM : 0;
    size_t to = column_at(row, row->end) + ROOM;

    return (Match){walk_to_column(buffer, line, from, tab_width).offset, walk_to_column(buffer, line, to, tab_width).offset};
}

static void draw_problems(const Row *row, size_t first, size_t last, DrawOptions options) {
    const Buffer *buffer = row->editor->buffer;
    size_t top = buffer_line_start(buffer, first);
    size_t bottom = buffer_line_end(buffer, last);
    // One line can have thousands of problems, so it isn't looked up again for each of them.
    size_t known = SIZE_MAX;
    Match text = {0};
    Match visible = {0};

    // Where they overlap, the worst one has to stay visible.
    for (int severity = PROBLEM_HINT; severity >= PROBLEM_ERROR; severity--) {
        for (size_t i = 0; i < options.problem_count && options.problems[i].start <= bottom; i++) {
            const Problem *problem = &options.problems[i];

            if ((int)problem->severity != severity || problem->end < top) {
                continue;
            }

            bool within = known != SIZE_MAX && problem->start >= text.start && problem->end <= text.end;
            size_t line = within ? known : problem->start > top ? buffer_line_at(buffer, problem->start) : first;
            size_t end = within ? known : problem->end < bottom ? buffer_line_at(buffer, problem->end) : last;

            for (; line <= end; line++) {
                if (line != known) {
                    text = (Match){buffer_line_start(buffer, line), buffer_line_end(buffer, line)};
                    visible = visible_part(row, line);
                    known = line;
                }

                if (problem->start <= visible.end && problem->end >= visible.start) {
                    draw_wave(row, line, view_line_top(row->view, line), problem);
                }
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

static void draw_line_number(const Row *row, size_t number, float y, float text_left, uint32_t color) {
    const FontSize *font = &row->view->font;
    float x = text_left - 2 * font->cell_width;

    for (; number > 0; number /= 10) {
        char digit = (char)('0' + number % 10);
        x -= font->cell_width;
        frame_character(row->frame, view_snap(row->view, (double)x), y, font->cell_width, font->line_height,
                        color, &digit, 1);
    }
}

// Goes on to an offset, or to the right edge.
static Place walk_on(const Row *row, Place place, size_t offset) {
    while (place.offset < offset && column_x(row, place.column) < row->end) {
        char cluster[CLUSTER_LIMIT];
        size_t size = walk_cluster(row->editor->buffer, place.offset, cluster);

        if (place.offset + size > offset) {
            break;
        }

        place.column += walk_columns(cluster, size, place.column, row->editor->tab_width);
        place.offset += size;
    }

    return place;
}

static void draw_matches(const Row *row, size_t first, size_t last, DrawOptions options) {
    const Buffer *buffer = row->editor->buffer;
    int tab_width = row->editor->tab_width;
    // Where matches could overlap, the ones to show depend on where the search begins. Beginning well before what is
    // visible, at multiples of a step, keeps them from changing at each move sideways. A match can have three times as
    // many bytes as the query.
    size_t step = 1024 + 3 * options.query_length;
    size_t column = column_at(row, row->start);
    size_t next = buffer_line_start(buffer, first);

    for (size_t line = first; options.query_length > 0 && line <= last; line++) {
        size_t offset = next;
        size_t end = buffer_line_end(buffer, line);
        next = walk_next(buffer, end);
        Place place = column > 0 ? walk_to_column(buffer, line, column, tab_width) : (Place){offset, 0};

        if (end - offset > step) {
            size_t steps = (place.offset - offset) / step;
            offset += steps > 1 ? (steps - 1) * step : 0;
            end = walk_next(buffer, walk_to_column(buffer, line, column_at(row, row->end), tab_width).offset);
        }

        float y = view_line_top(row->view, line);
        Match match;

        while (find_first(buffer, options.query, options.query_length, offset, end, &match)) {
            place = walk_on(row, place, match.start);
            size_t from = place.column;
            place = walk_on(row, place, match.end);
            draw_columns(row, y, from, place.column, row->theme->match);
            offset = match.end;
        }
    }
}

static uint32_t change_color(const Theme *theme, const LineChange *change) {
    return change->count == 0 ? theme->danger : change->old_count == 0 ? theme->added : theme->changed;
}

static float gap_height(const View *view) {
    return (float)view->gap_rows * view->font.line_height;
}

// The bars at the left edge, beside the line numbers.
static void draw_changes(Frame *frame, const View *view, const Theme *theme, DrawOptions options) {
    enum { BAR = 4, GAP_WIDTH = 10, GAP_HEIGHT = 4 };

    for (size_t i = 0; i < options.change_count; i++) {
        const LineChange *change = &options.changes[i];
        bool open = options.open_change && options.open_change->change.start == change->start;
        float top = view_line_top(view, change->start) - (open ? gap_height(view) : 0);
        float bottom = view_line_top(view, change->start + change->count);

        if (top - GAP_HEIGHT > view->height) {
            break;
        }

        if (bottom + GAP_HEIGHT < 0) {
            continue;
        }

        if (change->count == 0 && !open) {
            // Between the lines where the old ones were.
            frame_rectangle(frame, 0, top - GAP_HEIGHT / 2, GAP_WIDTH, GAP_HEIGHT, theme->danger);
            continue;
        }

        top = fmaxf(top, 0);
        frame_rectangle(frame, 0, top, BAR, fminf(bottom, view->height) - top, change_color(theme, change));
    }
}

// Where the changes of the whole text are, beside the handle of the scrollbar.
static void draw_change_map(Frame *frame, const View *view, const Editor *editor, const Theme *theme, Box handle,
                            DrawOptions options) {
    enum { WIDTH = 3, SHORTEST = 3 };
    float reached = -1;
    uint32_t color = 0;

    for (size_t i = 0; i < options.change_count; i++) {
        const LineChange *change = &options.changes[i];
        float top = view_snap(view, scroll_map(view, editor, change->start));
        float bottom = view_snap(view, scroll_map(view, editor, change->start + change->count));
        bottom = fmaxf(bottom, top + SHORTEST);

        // A long text can have many of them in the same place.
        if (bottom <= reached && change_color(theme, change) == color) {
            continue;
        }

        reached = bottom;
        color = change_color(theme, change);
        frame_rectangle(frame, handle.x, top, WIDTH, bottom - top, color);
    }
}

static void draw_tint(Frame *frame, const View *view, const Theme *theme, LineState state, float y, size_t rows,
                      float width) {
    float top = fmaxf(y, 0);
    float bottom = fminf(y + (float)rows * view->font.line_height, view->height);

    if (bottom > top) {
        frame_rectangle(frame, 0, top, width, bottom - top, (state_color(theme, state) & 0xFFFFFF00) | 0x24);
    }
}

// What is behind the lines that were added or removed.
static void draw_states(Frame *frame, const View *view, const Theme *theme, DrawOptions options, size_t first,
                        size_t last, float width) {
    for (size_t line = first; options.lines && line <= last; line++) {
        const ListedLine *listed = &options.lines[line];

        if (!listed->name && listed->state != LINE_SAME) {
            draw_tint(frame, view, theme, listed->state, view_line_top(view, line), 1, width);
        }
    }

    if (options.open_change) {
        const LineChange *change = &options.open_change->change;
        float top = view_line_top(view, change->start);
        draw_tint(frame, view, theme, LINE_REMOVED, top - gap_height(view), change->old_count, width);
        draw_tint(frame, view, theme, LINE_ADDED, top, change->count, width);
    }
}

static void draw_old_lines(const Row *row, View *view, const OpenChange *open) {
    float line_height = view->font.line_height;
    float top = view_line_top(view, open->change.start) - gap_height(view);
    size_t i = top < 0 ? (size_t)(-top / line_height) : 0;
    Editor old = {.buffer = (Buffer *)open->text, .selection_count = 1, .tab_width = row->editor->tab_width};
    Row old_row = *row;
    old_row.editor = &old;
    old_row.syntax = open->syntax;
    old_row.lines = NULL;
    old_row.link = NULL;

    for (; i < view->gap_rows; i++) {
        float y = view_snap(view, (double)top + (double)i * (double)line_height);

        if (y > view->height) {
            break;
        }

        size_t reached = draw_text(&old_row, open->change.old_start + i, y);
        view->widest = reached > view->widest ? reached : view->widest;
    }
}

static const char restore_label[] = "Restore";

Box restore_button(const View *view, const LineChange *change) {
    enum { PADDING = 8, MARGIN = 8 };
    float height = view->font.line_height;
    float width = (float)(sizeof restore_label - 1) * view->font.cell_width + 2 * PADDING;
    float bottom = view_line_top(view, change->start + change->count) - height;
    float top = fminf(fmaxf(view_line_top(view, change->start) - gap_height(view), 0), bottom);

    return (Box){view_snap(view, (double)(view->width - SCROLLBAR_WIDTH - MARGIN - width)), top, width, height};
}

static void draw_restore(Frame *frame, const View *view, const Theme *theme, const OpenChange *open) {
    Box box = restore_button(view, &open->change);
    float x = box.x + (box.width - (float)(sizeof restore_label - 1) * view->font.cell_width) / 2;
    frame_rectangle(frame, box.x, box.y, box.width, box.height, open->pointed ? theme->border : theme->raised);

    for (size_t i = 0; restore_label[i]; i++) {
        frame_character(frame, view_snap(view, (double)x + (double)i * (double)view->font.cell_width), box.y,
                        view->font.cell_width, box.height, theme->text, restore_label + i, 1);
    }
}

static bool is_new(const OpenChange *open, size_t line) {
    return open && line >= open->change.start && line < open->change.start + open->change.count;
}

void draw_editor(Frame *frame, View *view, const Editor *editor, const Theme *theme, DrawOptions options) {
    const Buffer *buffer = editor->buffer;
    const Selection *selection = &editor->selections[0];
    float text_left = view_text_left(view, editor);
    float line_height = view->font.line_height;
    float left = text_left - (float)view->scroll_x;
    Row row = {frame, view, theme, editor, options.syntax, options.lines, options.link, left, text_left, view->width};

    double top = fmax(0, view->scroll_y - (double)VIEW_TOP);
    size_t last_line = buffer_line_count(buffer) - 1;
    size_t first_row = (size_t)(top / (double)line_height);
    size_t first = view_line_in(view, first_row);
    size_t last = view_line_in(view, first_row + (size_t)(view->height / line_height) + 1);
    first = first > last_line ? last_line : first;
    last = last > last_line ? last_line : last;

    size_t current = buffer_line_at(buffer, selection->head);
    bool selecting = selection->anchor != selection->head;

    if (current >= first && current <= last && !selecting) {
        frame_rectangle(frame, 0, view_line_top(view, current), view->width, line_height, theme->current_line);
    }

    draw_states(frame, view, theme, options, first, last, view->width);

    for (size_t i = 0; i < options.use_count; i++) {
        size_t line = buffer_line_at(buffer, options.uses[i].start);

        if (line >= first && line <= last) {
            draw_range(&row, line, view_line_top(view, line), options.uses[i].start, options.uses[i].end, theme->use);
        }
    }

    draw_matches(&row, first, last, options);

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

    if (options.open_change) {
        draw_old_lines(&row, view, options.open_change);
    }

    draw_problems(&row, first, last, options);

    if (options.link) {
        draw_link_line(&row, first, last);
    }

    // Text scrolled sideways must not show under the line numbers.
    frame_rectangle(frame, 0, 0, text_left - 2, view->height, theme->background);
    draw_states(frame, view, theme, options, first, last, text_left - 2);

    if (options.cursor_visible) {
        Box cursor = view_cursor(view, editor);
        bool visible = cursor.x >= text_left - 1 && cursor.y + cursor.height > 0 && cursor.y < view->height;

        if (visible) {
            frame_rectangle(frame, cursor.x - 1, cursor.y, cursor.width, cursor.height, theme->accent);
        }
    }

    for (size_t line = first; line <= last; line++) {
        const Problem *problem = problem_on(buffer, line, options);
        bool strong = options.lines ? options.lines[line].strong : line == current;
        uint32_t color = strong ? theme->text : theme->muted;
        color = options.lines && options.lines[line].state == LINE_ADDED ? theme->added : color;
        color = !strong && is_new(options.open_change, line) ? theme->added : color;
        color = problem && problem->severity <= PROBLEM_WARNING ? severity_color(theme, problem->severity) : color;
        draw_line_number(&row, options.lines ? options.lines[line].number : line + 1, view_line_top(view, line), text_left, color);
    }

    draw_changes(frame, view, theme, options);

    if (options.open_change) {
        draw_restore(frame, view, theme, options.open_change);
    }

    Box handle = scroll_handle(view, editor);

    if (handle.height > 0) {
        draw_change_map(frame, view, editor, theme, handle, options);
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
    inner.gap_rows = 0;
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

void draw_field(Frame *frame, const View *view, const Editor *field, const Theme *theme, Box text, const char *hint,
                bool cursor_visible) {
    View inner = field_view(view, field, text);
    const Selection *selection = &field->selections[0];
    float cell = view->font.cell_width;
    Row row = {frame, &inner, theme, field, NULL, NULL, NULL, text.x - (float)inner.scroll_x, text.x, text.x + text.width};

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
