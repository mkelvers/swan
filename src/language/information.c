#include "information.h"

#include "editor/find.h"
#include "editor/text/allocate.h"
#include "editor/text/walk.h"
#include "markdown.h"
#include "searching.h"
#include "sides.h"
#include "view/popup.h"
#include "view/scroll.h"

#include <math.h>
#include <string.h>

#define LEAVE_SECONDS 0.3

static struct {
    Note note;
    Match place;
    bool of_mouse;
    size_t top;
    size_t select_from;
    size_t select_to;
    Match clicked_unit;
    int clicks;
    bool leaving;
    double left;
    bool asking;
    Match word;
    bool replacing; // The open popup is about something else, and stays if there is no answer.
} popup;

void close_popup(void) {
    popup.asking = false;
    popup.leaving = false;

    if (has_popup()) {
        note_free(&popup.note);
        platform_redraw();
    }
}

static void open_popup(Note note, Match place, bool of_mouse) {
    close_popup();
    popup.note = note;
    popup.select_from = 0;
    popup.select_to = 0;
    popup.clicked_unit = (Match){0, 0};
    popup.place = place;
    popup.top = 0;
    popup.of_mouse = of_mouse;
    platform_redraw();
}

bool has_popup(void) {
    return popup.note.length > 0;
}

bool is_asking(void) {
    return popup.asking;
}

static bool touches(const Problem *problem, size_t offset) {
    // A problem without any text is still shown at the character there.
    size_t end = problem->end > problem->start ? problem->end : problem->end + 1;

    return offset >= problem->start && offset < end;
}

static void add_gap(Note *note) {
    note_add(note, "\n\n", note->length > 0 ? 2 : 0, 0);
}

// Empty if there are none. `place` is where all of them overlap.
static Note problems_at(size_t offset, Match *place) {
    size_t count;
    const Problem *problems = server_problems(app.server, app.left.path, &count);
    Note note = {0};
    *place = (Match){0, SIZE_MAX};

    for (size_t i = 0; i < count && problems[i].start <= offset; i++) {
        if (touches(&problems[i], offset)) {
            add_gap(&note);
            note_add(&note, problems[i].message, strlen(problems[i].message), 0);
            place->start = problems[i].start;
            place->end = problems[i].end < place->end ? problems[i].end : place->end;
        }
    }

    return note;
}

static Box popup_anchor(void) {
    return view_character(&app.left.view, &app.left.editor, popup.place.start);
}

bool over_popup(float x, float y) {
    if (!has_popup()) {
        return false;
    }

    size_t limit;
    Box box = popup_box(&app.left.view, popup_anchor(), &popup.note, &limit);

    return inside(box, x - app.left.x, y - app.left.y);
}

static bool between_word_and_popup(float x, float y) {
    if (!has_popup()) {
        return false;
    }

    size_t limit;
    Box word = popup_anchor();
    Box box = popup_box(&app.left.view, word, &popup.note, &limit);
    size_t last = popup.place.end > popup.place.start ? popup.place.end - 1 : popup.place.start;
    Box end = view_character(&app.left.view, &app.left.editor, last);
    float word_right = end.y == word.y ? end.x + end.width : word.x + word.width;
    float left = fminf(word.x, box.x);
    float right = fmaxf(word_right, box.x + box.width);
    float top = box.y > word.y ? word.y + word.height : box.y + box.height;
    float bottom = box.y > word.y ? box.y : word.y;

    return inside((Box){left, top, right - left, bottom - top}, x - app.left.x, y - app.left.y);
}

static bool over_match(Match match, float x, float y) {
    size_t offset;

    return character_at(x, y, &offset) && offset >= match.start && offset < match.end;
}

bool popup_blocks(float x, float y) {
    bool selected = popup.select_from != popup.select_to;

    return has_popup() && (!popup.of_mouse || selected || !between_word_and_popup(x, y));
}

static void leave_popup(void *unused) {
    (void)unused;

    // The mouse may have come back, and left again a moment ago.
    if (popup.leaving && platform_time() - popup.left >= LEAVE_SECONDS - 0.01) {
        close_popup();
    }
}

void move_near_popup(float x, float y) {
    // One with selected text stays, so that there is time to copy it.
    if ((!has_popup() && !popup.asking) || !popup.of_mouse || popup.select_from != popup.select_to) {
        return;
    }

    if (popup.asking && popup.replacing && !over_match(popup.word, x, y)) {
        popup.asking = false;
    }

    bool over = over_match(has_popup() ? popup.place : popup.word, x, y);

    if (over || over_popup(x, y) || between_word_and_popup(x, y)) {
        popup.leaving = false;
    } else if (!has_popup()) {
        close_popup();
    } else if (!popup.leaving) {
        popup.leaving = true;
        popup.left = platform_time();
        platform_after(LEAVE_SECONDS, leave_popup, NULL);
    }
}

void scroll_popup(long rows) {
    size_t limit;
    popup_box(&app.left.view, popup_anchor(), &popup.note, &limit);
    long top = (long)popup.top + rows;
    popup.top = top < 0 ? 0 : (size_t)top > limit ? limit : (size_t)top;
    platform_redraw();
}

static Match popup_selection(void) {
    bool forward = popup.select_from < popup.select_to;

    return forward ? (Match){popup.select_from, popup.select_to} : (Match){popup.select_to, popup.select_from};
}

static size_t popup_offset(float x, float y) {
    return popup_offset_at(&app.left.view, popup_anchor(), &popup.note, popup.top, x - app.left.x, y - app.left.y);
}

static Match popup_unit(size_t offset) {
    Match unit = {offset, offset};
    char *text = allocate(popup.note.length);
    memcpy(text, popup.note.text, popup.note.length);
    Buffer *buffer = buffer_new(text, popup.note.length);

    if (popup.clicks == 2) {
        walk_word(buffer, offset, &unit.start, &unit.end);
    } else if (popup.clicks >= 3) {
        size_t line = buffer_line_at(buffer, offset);
        unit = (Match){buffer_line_start(buffer, line), buffer_line_end(buffer, line)};
    }

    buffer_free(buffer);

    return unit;
}

void click_popup(float x, float y, int clicks, bool extend) {
    popup.clicks = extend ? 1 : clicks;
    popup.clicked_unit = extend ? (Match){popup.select_from, popup.select_from} : popup_unit(popup_offset(x, y));
    popup.leaving = false;
    drag_in_popup(x, y);
}

void drag_in_popup(float x, float y) {
    if (!has_popup()) {
        return;
    }

    Match unit = popup_unit(popup_offset(x, y));
    bool backward = unit.start < popup.clicked_unit.start;
    popup.select_from = backward ? popup.clicked_unit.end : popup.clicked_unit.start;
    popup.select_to = backward ? unit.start : unit.end;
    platform_redraw();
}

int side_of_popup(float y) {
    if (!has_popup()) {
        return 0;
    }

    size_t limit;
    Box box = popup_box(&app.left.view, popup_anchor(), &popup.note, &limit);
    y -= app.left.y;

    return y < box.y ? -1 : y > box.y + box.height;
}

bool copy_from_popup(void) {
    Match selected = popup_selection();

    if (!has_popup() || selected.start == selected.end) {
        return false;
    }

    platform_copy(popup.note.text + selected.start, selected.end - selected.start);

    return true;
}

void open_note_at(size_t offset, const char *text) {
    Note note = {0};
    note_add(&note, text, strlen(text), 0);
    open_popup(note, (Match){offset, offset}, false);
}

void open_note(const char *note) {
    open_note_at(app.left.editor.selections[0].head, note);
}

static void described(const char *description, bool markdown) {
    if (!popup.asking) {
        return;
    }

    if (popup.leaving) {
        popup.asking = false;
        return;
    }

    bool of_mouse = popup.of_mouse;
    Match place;
    Note note = problems_at(popup.word.start, &place);

    if (description) {
        add_gap(&note);

        if (markdown) {
            add_markdown(&note, description, app.left.path);
        } else {
            note_add(&note, description, strlen(description), 0);
        }
    }

    if (note.length > 0) {
        // The problems are already open, and some of their text may be selected.
        size_t anchor = has_popup() && popup.select_from < note.length ? popup.select_from : 0;
        size_t head = has_popup() && popup.select_to < note.length ? popup.select_to : 0;
        Match unit = has_popup() && popup.clicked_unit.end <= note.length ? popup.clicked_unit : (Match){0, 0};
        open_popup(note, popup.word, of_mouse);
        popup.clicked_unit = unit;
        popup.select_from = anchor;
        popup.select_to = head;
    } else if (!of_mouse) {
        open_note("No information found.");
    }

    popup.asking = false;
}

void describe_at(size_t offset, bool of_mouse) {
    Match place;
    Note note = problems_at(offset, &place);
    bool found = note.length > 0;
    bool word = walk_is_word(app.left.editor.buffer, offset);
    bool replacing = of_mouse && has_popup() && !found;

    if (!replacing) {
        close_popup();
    }

    if (found) {
        open_popup(note, place, of_mouse);
    }

    if (word) {
        walk_word(app.left.editor.buffer, offset, &popup.word.start, &popup.word.end);
        popup.of_mouse = of_mouse;
        popup.replacing = replacing;
        popup.asking = server_describe(app.server, app.left.path, offset, described);
    }

    if (!found && !popup.asking && !of_mouse) {
        open_note("No information found.");
    }
}

void go_to_problem(bool forward) {
    size_t count;
    const Problem *problems = server_problems(app.server, app.left.path, &count);
    size_t head = app.left.editor.selections[0].head;
    const Problem *found = NULL;

    if (count == 0) {
        return;
    }

    for (size_t i = 0; i < count; i++) {
        const Problem *problem = &problems[forward ? i : count - 1 - i];

        if (forward ? problem->start > head : problem->start < head) {
            found = problem;
            break;
        }
    }

    found = found ? found : &problems[forward ? 0 : count - 1];
    leave_find_field();
    editor_select(&app.left.editor, found->start, found->start);
    scroll_to_cursor(&app.left.view, &app.left.editor, REVEAL_CENTER);
    Match place;
    Note note = problems_at(found->start, &place);
    open_popup(note, place, false);
}

void draw_open_popup(Frame *frame, const Theme *theme) {
    if (has_popup()) {
        size_t first = frame->count;
        draw_popup(frame, &app.left.view, theme, popup_anchor(), &popup.note, popup.top, popup_selection());
        frame_move(frame, first, app.left.x, app.left.y);
    }
}

void stop_informing(void) {
    note_free(&popup.note);
    memset(&popup, 0, sizeof popup);
}
