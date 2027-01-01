#include "draw.h"

#include "editor/text/allocate.h"
#include "editor/text/unicode.h"
#include "editor/text/walk.h"
#include "scroll.h"
#include "words.h"

#include <math.h>
#include <string.h>

// Finding the left edge can take a walk through the whole line, so that happens once for each frame.
typedef struct {
    size_t start;
    size_t end;
    Place left;
    Place composed; // Where the text goes on after what is composed. On other lines, the offset is SIZE_MAX.
} Shown;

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
    const Shown *shown;
    size_t first;
    size_t last;
} Row;

static float column_x(const Row *row, size_t column) {
    return view_snap(row->view, (double)row->left + (double)column * (double)row->view->font.cell_width);
}

static size_t column_at(const Row *row, float x) {
    // Far along a very long line, a float is too coarse to divide.
    return x > row->left ? (size_t)(((double)x - (double)row->left) / (double)row->view->font.cell_width) : 0;
}

static Place walk_over_next(const Row *row, Place place) {
    char cluster[CLUSTER_LIMIT];
    size_t size = walk_cluster(row->editor->buffer, place.offset, cluster);
    place.column += walk_columns(cluster, size, place.column, row->editor->tab_width);
    place.offset += size;

    return place;
}

// What is composed moves the text after it, also when it is itself before the edge.
static void make_room(const Row *row, size_t line, size_t first, Shown *shown) {
    const Editor *editor = row->editor;
    size_t head = editor->selections[0].head;

    if (editor->composition.length == 0 || head < shown->start || head > shown->end) {
        return;
    }

    Place place = walk_to_offset(editor->buffer, line, head, editor->tab_width);
    shown->composed = (Place){place.offset, view_composed(editor, editor->composition.length, place.column)};

    if (place.offset >= shown->left.offset) {
        return;
    }

    shown->left = place;

    for (place = shown->composed; place.column <= first; place = walk_over_next(row, place)) {
        shown->left = place;

        if (place.offset == shown->end) {
            break;
        }
    }
}

static Shown show_line(const Row *row, size_t line) {
    // What is one column wide even without text, such as an underline, must not reach the edge from before it.
    enum { ROOM = 2 };
    const Buffer *buffer = row->editor->buffer;
    size_t start = buffer_line_start(buffer, line);
    size_t column = column_at(row, row->start);
    size_t first = column > ROOM ? column - ROOM : 0;
    Place left = first > 0 ? walk_to_column(buffer, line, first, row->editor->tab_width) : (Place){start, 0};
    Shown shown = {start, buffer_line_end(buffer, line), left, {SIZE_MAX, 0}};
    make_room(row, line, first, &shown);

    return shown;
}

static const Shown *shown_line(const Row *row, size_t line) {
    return &row->shown[line - row->first];
}

static size_t line_of(const Row *row, size_t offset) {
    size_t low = row->first;
    size_t high = row->last;

    while (low < high) {
        size_t middle = high - (high - low) / 2;

        if (shown_line(row, middle)->start <= offset) {
            low = middle;
        } else {
            high = middle - 1;
        }
    }

    return low;
}

static Place past_composition(const Shown *shown, Place place) {
    return place.offset == shown->composed.offset ? shown->composed : place;
}

static Place walk_to_start(const Row *row, const Shown *shown, Place place, size_t offset) {
    while (place.offset < offset && column_x(row, place.column) < row->end) {
        Place next = walk_over_next(row, past_composition(shown, place));

        if (next.offset > offset) {
            break;
        }

        place = next;
    }

    // A range that starts earlier has what is composed inside it.
    return offset < shown->composed.offset ? place : past_composition(shown, place);
}

static Place walk_to_end(const Row *row, const Shown *shown, Place place, size_t offset) {
    size_t end = offset < shown->end ? offset : shown->end;

    while (place.offset < end && column_x(row, place.column) < row->end) {
        place = walk_over_next(row, past_composition(shown, place));
    }

    return place.offset < offset ? past_composition(shown, place) : place;
}

// Without going on from the last place, a line with many ranges would be walked again for each.
static Place walk_from(const Row *row, const Shown *shown, Place last, size_t offset) {
    bool on_the_way = last.offset >= shown->left.offset && last.offset <= offset;

    return walk_to_start(row, shown, on_the_way ? last : shown->left, offset);
}

#define INVISIBLE_SIGN "\xE2\xAC\x9A"

static bool is_selector(uint32_t point) {
    return (point >= 0xFE00 && point <= 0xFE0F) || (point >= 0xE0100 && point <= 0xE01EF);
}

static bool is_tag(uint32_t point) {
    return point >= 0xE0020 && point <= 0xE007F;
}

static bool draws_nothing(uint32_t point) {
    switch (point) {
    case 0x180E: // Fonts have a picture for this one, which belongs in Mongolian words.
        return false;
    case 0x034F:
    case 0x115F:
    case 0x1160:
    case 0x17B4:
    case 0x17B5:
    case 0x200C:
    case 0x200D:
    case 0x3164:
    case 0xFFA0:
    case 0xFFFC:
        return true;
    default:
        return is_selector(point) || is_tag(point) || unicode_is_control(point);
    }
}

static bool is_invisible(const char *cluster, size_t size) {
    size_t step;

    for (size_t i = 0; i < size; i += step) {
        if (!draws_nothing(unicode_decode(cluster + i, size - i, &step))) {
            return false;
        }
    }

    return true;
}

static bool find_sign(const char *cluster, size_t size, char sign[3]) {
    enum { DELETE = 0x7F, NEXT_LINE = 0x85, LINE_SEPARATOR = 0x2028, PARAGRAPH_SEPARATOR = 0x2029 };
    size_t decoded;
    uint32_t point = unicode_decode(cluster, size, &decoded);

    if (point < 0x20 || point == DELETE) {
        char picture[] = {'\xE2', '\x90', (char)(point == DELETE ? 0xA1 : 0x80 + point)};
        memcpy(sign, picture, sizeof picture);
    } else if (point == REPLACEMENT_CHARACTER && decoded == size) {
        memcpy(sign, "\xEF\xBF\xBD", 3);
    } else if (point == NEXT_LINE || point == LINE_SEPARATOR || point == PARAGRAPH_SEPARATOR) {
        memcpy(sign, "\xE2\x90\xA4", 3);
    } else if (is_invisible(cluster, size)) {
        memcpy(sign, INVISIBLE_SIGN, 3);
    } else {
        return false;
    }

    return true;
}

static void draw_cluster(const Row *row, float y, size_t column, size_t columns, const char *cluster, size_t size,
                         uint32_t color) {
    if ((*cluster == ' ' && size == 1) || *cluster == '\t') {
        return;
    }

    const FontSize *font = &row->view->font;
    float width = (float)columns * font->cell_width;
    char sign[3];
    bool plain = size == 1 && *cluster > ' ' && *cluster < 0x7F;
    bool replaced = !plain && find_sign(cluster, size, sign);
    frame_character(row->frame, column_x(row, column), y, width, font->line_height,
                    replaced ? row->theme->muted : color, replaced ? sign : cluster, replaced ? sizeof sign : size);
}

static void draw_composition(const Row *row, float y, size_t column) {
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
}

static bool is_accent_or_symbol_mark(uint32_t point) {
    return (point >= 0x1AB0 && point <= 0x1AFF) || (point >= 0x1DC0 && point <= 0x1DFF) ||
           (point >= 0x20D0 && point <= 0x20FF) || (point >= 0xFE20 && point <= 0xFE2F);
}

static bool may_join(uint32_t point) {
    enum { FIRST_THAT_JOINS = 0x590, COPYRIGHT = 0xA9, REGISTERED = 0xAE };
    bool latin_or_greek = point >= 0x1E00 && point <= 0x1FFF;

    return (point >= FIRST_THAT_JOINS && !latin_or_greek && !is_accent_or_symbol_mark(point)) || point == COPYRIGHT ||
           point == REGISTERED;
}

static bool has_stray_joiner(const char *cluster, size_t size) {
    size_t step;
    uint32_t first = unicode_decode(cluster, size, &step);
    bool may_be_keycap = (first >= '0' && first <= '9') || first == '#' || first == '*';

    if (step == size || may_join(first) || draws_nothing(first)) {
        return false;
    }

    bool stray = false;

    for (size_t i = step; i < size; i += step) {
        uint32_t point = unicode_decode(cluster + i, size - i, &step);
        bool joiner = point == 0x200C || point == 0x200D;

        if (may_join(point) && !draws_nothing(point)) {
            return false;
        }

        stray |= joiner || is_tag(point) || (is_selector(point) && !(may_be_keycap && point <= 0xFE0F));
    }

    return stray;
}

static bool may_join_next(const Buffer *buffer, size_t offset) {
    char next[4];
    size_t length = buffer_read(buffer, offset, sizeof next, next);
    size_t size;

    return length > 0 && may_join(unicode_decode(next, length, &size));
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
        return theme->deleted;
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

static size_t draw_text(const Row *row, size_t line, const Shown *shown, float y) {
    const Buffer *buffer = row->editor->buffer;
    size_t first = column_at(row, row->start);
    Place place = shown->left;

    while (place.offset <= shown->end && column_x(row, place.column) < row->end) {
        if (past_composition(shown, place).column > place.column) {
            draw_composition(row, y, place.column);
            place = shown->composed;
        }

        if (place.offset == shown->end) {
            break;
        }

        char cluster[CLUSTER_LIMIT];
        size_t size = walk_cluster(buffer, place.offset, cluster);
        size_t columns = walk_columns(cluster, size, place.column, row->editor->tab_width);

        if (place.column + columns > first) {
            uint32_t color = text_color(row, line, shown->start, place.offset);
            draw_cluster(row, y, place.column, columns, cluster, size, color);

            if (size > 1 && has_stray_joiner(cluster, size) && !may_join_next(buffer, place.offset + size)) {
                draw_cluster(row, y, place.column, columns, INVISIBLE_SIGN, sizeof INVISIBLE_SIGN - 1, row->theme->muted);
            }
        }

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

static Place draw_range(const Row *row, size_t line, Place last, size_t start, size_t end, uint32_t color) {
    const Shown *shown = shown_line(row, line);
    bool continues = end > shown->end && line + 1 < buffer_line_count(row->editor->buffer);

    if (start == end || end <= shown->start || start > shown->end || (start == shown->end && !continues)) {
        return last;
    }

    Place from = walk_from(row, shown, last, start);
    Place to = walk_to_end(row, shown, from, end);
    draw_columns(row, view_line_top(row->view, line), from.column, to.column + continues, color);

    return from;
}

static void draw_link_line(const Row *row) {
    size_t line = line_of(row, row->link->start);
    const Shown *shown = shown_line(row, line);

    if (row->link->start < shown->start || row->link->start > shown->end) {
        return;
    }

    Place from = walk_to_start(row, shown, shown->left, row->link->start);
    Place to = walk_to_end(row, shown, from, row->link->end);
    float left = fmaxf(column_x(row, from.column), row->start);
    float right = fminf(column_x(row, to.column), row->end);

    if (right > left) {
        float y = view_line_top(row->view, line) + row->view->font.line_height - 2;
        frame_rectangle(row->frame, left, y, right - left, 1, row->theme->link);
    }
}

static uint32_t severity_color(const Theme *theme, Severity severity) {
    return severity == PROBLEM_ERROR ? theme->error : severity == PROBLEM_WARNING ? theme->warning : theme->muted;
}

static Place draw_wave(const Row *row, size_t line, Place last, const Problem *problem) {
    const Shown *shown = shown_line(row, line);

    if (problem->start > shown->end) {
        return last;
    }

    Place from = walk_from(row, shown, last, problem->start);
    Place to = walk_to_end(row, shown, from, problem->end);

    if (to.column == from.column && problem->start < shown->start) {
        return last;
    }

    float left = fmaxf(column_x(row, from.column), row->start);
    float right = fminf(column_x(row, to.column > from.column ? to.column : from.column + 1), row->end);
    float step = 1 / row->view->scale;
    float bottom = view_line_top(row->view, line) + row->view->font.line_height - 1;
    uint32_t color = severity_color(row->theme, problem->severity);

    for (float x = left; x < right; x += step) {
        float phase = fmodf(x - column_x(row, 0) + 4096, 4);
        float height = phase < 2 ? phase : 4 - phase;
        frame_rectangle(row->frame, x, view_snap(row->view, (double)(bottom - 1 - height)), step, 1, color);
    }

    return from;
}

static void draw_problems(const Row *row, DrawOptions options) {
    size_t top = shown_line(row, row->first)->start;
    size_t bottom = shown_line(row, row->last)->end;

    // The worst problem has to be drawn last, so that it stays visible.
    for (int severity = PROBLEM_HINT; severity >= PROBLEM_ERROR; severity--) {
        Place last = {0};

        for (size_t i = 0; i < options.problem_count && options.problems[i].start <= bottom; i++) {
            const Problem *problem = &options.problems[i];

            if ((int)problem->severity != severity || problem->end < top) {
                continue;
            }

            size_t end = line_of(row, problem->end);

            for (size_t line = line_of(row, problem->start); line <= end; line++) {
                last = draw_wave(row, line, last, problem);
            }
        }
    }
}

static const Problem *problem_on(const Shown *shown, DrawOptions options) {
    size_t low = 0;
    size_t high = options.problem_count;
    const Problem *worst = NULL;

    while (low < high) {
        size_t middle = (low + high) / 2;

        if (options.problems[middle].start < shown->start) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    for (; low < options.problem_count && options.problems[low].start <= shown->end; low++) {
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

        if (cut || !is_blank(cluster, size)) {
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

static void draw_matches(const Row *row, DrawOptions options) {
    enum { LONG_LINE = 256 };
    const Buffer *buffer = row->editor->buffer;
    // Other cases of its letters can have three times as many bytes.
    size_t longest_match = 3 * options.query_length;

    for (size_t line = row->first; options.query_length > 0 && line <= row->last; line++) {
        const Shown *shown = shown_line(row, line);
        size_t end = shown->end;
        Place place = shown->left;
        bool cut = place.offset - shown->start > longest_match;
        size_t offset = cut ? place.offset - longest_match : shown->start;

        if (end - offset > LONG_LINE) {
            end = walk_next(buffer, walk_to_start(row, shown, place, end).offset);
        }

        float y = view_line_top(row->view, line);
        Match match;

        while (find_covered(buffer, options.query, options.query_length, offset, end, &match)) {
            place = walk_to_start(row, shown, place, match.start);
            size_t from = place.column;
            place = walk_to_end(row, shown, place, match.end);
            draw_columns(row, y, from, place.column, row->theme->search_result);
            offset = match.end;
        }
    }
}

static uint32_t change_color(const Theme *theme, const LineChange *change) {
    return change->count == 0 ? theme->deleted : change->old_count == 0 ? theme->added : theme->changed;
}

static float gap_height(const View *view) {
    return (float)view->gap_rows * view->font.line_height;
}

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
            frame_rectangle(frame, 0, top - GAP_HEIGHT / 2, GAP_WIDTH, GAP_HEIGHT, theme->deleted);
            continue;
        }

        top = fmaxf(top, 0);
        frame_rectangle(frame, 0, top, BAR, fminf(bottom, view->height) - top, change_color(theme, change));
    }
}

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

        // A long text can have many changes in the same place.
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

        size_t line = open->change.old_start + i;
        Shown shown = show_line(&old_row, line);
        size_t reached = draw_text(&old_row, line, &shown, y);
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
    frame_rectangle(frame, box.x, box.y, box.width, box.height, open->pointed ? theme->border : theme->panel);

    for (size_t i = 0; restore_label[i]; i++) {
        frame_character(frame, view_snap(view, (double)x + (double)i * (double)view->font.cell_width), box.y,
                        view->font.cell_width, box.height, theme->text, restore_label + i, 1);
    }
}

static void draw_more(const Row *row, float y) {
    for (size_t i = 0; i < 3; i++) {
        frame_character(row->frame, column_x(row, i), y, row->view->font.cell_width, row->view->font.line_height,
                        row->theme->muted, ".", 1);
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
    Row row = {
        .frame = frame,
        .view = view,
        .theme = theme,
        .editor = editor,
        .syntax = options.syntax,
        .lines = options.lines,
        .link = options.link,
        .left = left,
        .start = text_left,
        .end = view->width,
    };

    double top = fmax(0, view->scroll_y - (double)VIEW_TOP);
    size_t last_line = buffer_line_count(buffer) - 1;
    size_t first_row = (size_t)(top / (double)line_height);
    size_t first = view_line_in(view, first_row);
    size_t last = view_line_in(view, first_row + (size_t)(view->height / line_height) + 1);
    first = first > last_line ? last_line : first;
    last = last > last_line ? last_line : last;

    Shown *shown = allocate((last - first + 1) * sizeof *shown);

    for (size_t line = first; line <= last; line++) {
        shown[line - first] = show_line(&row, line);
    }

    row.shown = shown;
    row.first = first;
    row.last = last;

    size_t current = buffer_line_at(buffer, selection->head);
    bool selecting = selection->anchor != selection->head;

    if (current >= first && current <= last && !selecting) {
        frame_rectangle(frame, 0, view_line_top(view, current), view->width, line_height, theme->current_line);
    }

    draw_states(frame, view, theme, options, first, last, view->width);

    Place place = {0};

    for (size_t i = 0; i < options.use_count; i++) {
        const Use *use = &options.uses[i];

        if (use->start >= shown[0].start && use->start <= shown[last - first].end) {
            place = draw_range(&row, line_of(&row, use->start), place, use->start, use->end, theme->same_name);
        }
    }

    draw_matches(&row, options);

    bool visible_message = options.message_visible && !selecting && current >= first && current <= last;
    const Problem *message = visible_message ? problem_on(&shown[current - first], options) : NULL;

    for (size_t line = first; line <= last; line++) {
        float y = view_line_top(view, line);

        if (selecting) {
            draw_range(&row, line, (Place){0}, selection_start(selection), selection_end(selection), theme->selection);
        }

        size_t reached = draw_text(&row, line, &shown[line - first], y);

        if (message && line == current) {
            draw_message(&row, y, reached, message);
        }

        size_t length = shown[line - first].end - shown[line - first].start;
        view->widest = reached > view->widest ? reached : view->widest;
        view->widest = length > view->widest ? length : view->widest;
    }

    if (view->dots_at_end && last == last_line) {
        draw_more(&row, view_line_top(view, last) + line_height);
    }

    if (options.open_change) {
        draw_old_lines(&row, view, options.open_change);
    }

    draw_problems(&row, options);

    if (options.link) {
        draw_link_line(&row);
    }

    // Covers text that is scrolled sideways under the line numbers.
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
        const Problem *problem = problem_on(&shown[line - first], options);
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

    free(shown);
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
    Row row = {
        .frame = frame,
        .view = &inner,
        .theme = theme,
        .editor = field,
        .left = text.x - (float)inner.scroll_x,
        .start = text.x,
        .end = text.x + text.width,
    };
    Shown shown = show_line(&row, 0);
    row.shown = &shown;

    if (selection->anchor != selection->head) {
        Place from = walk_to_start(&row, &shown, shown.left, selection_start(selection));
        Place to = walk_to_end(&row, &shown, from, selection_end(selection));
        draw_columns(&row, text.y, from.column, to.column, theme->selection);
    }

    if (buffer_length(field->buffer) == 0 && field->composition.length == 0) {
        for (size_t i = 0; hint[i]; i++) {
            frame_character(frame, column_x(&row, i), text.y, cell, view->font.line_height, theme->muted, hint + i, 1);
        }
    }

    draw_text(&row, 0, &shown, text.y);

    if (cursor_visible) {
        size_t column = walk_to_offset(field->buffer, 0, selection->head, field->tab_width).column;
        column = view_composed(field, field->composition.cursor, column);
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
    frame_rectangle(frame, box.x, box.y, box.width, box.height, theme->panel);
    draw_field(frame, view, field, theme, find_text_box(view), "Find", state.focused && state.cursor_visible);

    for (size_t i = 0; state.missing && i < sizeof missing_label - 1; i++) {
        frame_character(frame, view_snap(view, (double)(label_left + (float)i * cell)), y, cell,
                        view->font.line_height, theme->error, missing_label + i, 1);
    }
}
