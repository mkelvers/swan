#include "information.h"

#include "editor/find.h"
#include "editor/text/allocate.h"
#include "editor/text/walk.h"
#include "previewing.h"
#include "searching.h"
#include "view/popup.h"
#include "view/scroll.h"

#include <string.h>

#define LEAVE_SECONDS 0.3

static struct {
    char *text;
    Side *side; // Also while the server is asked for one.
    Match place;
    bool of_mouse;
    size_t top;
    bool leaving;
    double left;
    bool asking;
    Match word;
} popup;

void close_popup(void) {
    close_preview();
    popup.asking = false;
    popup.leaving = false;

    if (popup.text) {
        free(popup.text);
        popup.text = NULL;
        platform_redraw();
    }
}

static void open_popup(Side *side, char *text, Match place, bool of_mouse) {
    close_popup();
    popup.side = side;
    popup.text = text;
    popup.place = place;
    popup.top = 0;
    popup.of_mouse = of_mouse;
    platform_redraw();
}

bool has_popup(void) {
    return popup.text;
}

bool is_asking(void) {
    return popup.asking;
}

bool popup_is_on(const Side *side) {
    return popup.side == side;
}

static bool touches(const Problem *problem, size_t offset) {
    // One without any text still shows under the character that it is at.
    size_t end = problem->end > problem->start ? problem->end : problem->end + 1;

    return offset >= problem->start && offset < end;
}

// Returns NULL if there are none. The place is where all of them are.
static char *problems_at(const Side *side, size_t offset, Match *place) {
    size_t count;
    const Problem *problems = server_problems(app.server, side->path, &count);
    char *text = NULL;
    size_t length = 0;
    *place = (Match){0, SIZE_MAX};

    for (size_t i = 0; i < count && problems[i].start <= offset; i++) {
        if (touches(&problems[i], offset)) {
            size_t size = strlen(problems[i].message) + sizeof "\n\n";
            text = reallocate(text, length + size);
            length += (size_t)snprintf(text + length, size, "%s%s", length ? "\n\n" : "", problems[i].message);
            place->start = problems[i].start;
            place->end = problems[i].end < place->end ? problems[i].end : place->end;
        }
    }

    return text;
}

static Box popup_anchor(void) {
    return view_character(&popup.side->view, &popup.side->editor, popup.place.start);
}

bool over_popup(float x, float y) {
    if (!popup.text) {
        return false;
    }

    // Reaches over the gap to the word.
    size_t limit;
    Box box = popup_box(&popup.side->view, popup_anchor(), popup.text, &limit);

    return inside((Box){box.x, box.y - 3, box.width, box.height + 6}, x - popup.side->x,
                  y - popup.side->y);
}

static void leave_popup(void *unused) {
    (void)unused;

    // The mouse may have come back, and left again a moment ago.
    if (popup.leaving && platform_time() - popup.left >= LEAVE_SECONDS - 0.01) {
        close_popup();
    }
}

void move_near_popup(float x, float y) {
    if ((!popup.text && !popup.asking) || !popup.of_mouse) {
        return;
    }

    size_t offset;
    Match place = popup.text ? popup.place : popup.word;
    bool over = side_at(x) == popup.side && character_at(popup.side, x, y, &offset) && offset >= place.start &&
                offset < place.end;

    if (over || over_popup(x, y)) {
        popup.leaving = false;
    } else if (!popup.text) {
        close_popup();
    } else if (!popup.leaving) {
        popup.leaving = true;
        popup.left = platform_time();
        platform_after(LEAVE_SECONDS, leave_popup, NULL);
    }
}

void scroll_popup(long rows) {
    size_t limit;
    popup_box(&popup.side->view, popup_anchor(), popup.text, &limit);
    long top = (long)popup.top + rows;
    popup.top = top < 0 ? 0 : (size_t)top > limit ? limit : (size_t)top;
    platform_redraw();
}

void open_note_at(Side *side, size_t offset, const char *note) {
    open_popup(side, duplicate(note), (Match){offset, offset}, false);
}

void open_note(const char *note) {
    open_note_at(app.side, app.side->editor.selections[0].head, note);
}

static void described(const char *description) {
    if (!popup.asking) {
        return;
    }

    if (popup.leaving) {
        popup.asking = false;
        return;
    }

    bool of_mouse = popup.of_mouse;
    Match place;
    char *text = problems_at(popup.side, popup.word.start, &place);

    if (description && text) {
        size_t length = strlen(text);
        size_t size = strlen(description) + sizeof "\n\n";
        text = reallocate(text, length + size);
        snprintf(text + length, size, "\n\n%s", description);
    } else if (description) {
        text = duplicate(description);
    }

    if (text) {
        open_popup(popup.side, text, popup.word, of_mouse);
    } else if (!of_mouse) {
        open_note("No information found.");
    }

    popup.asking = false;
}

void describe_at(Side *side, size_t offset, bool of_mouse) {
    Match place;
    char *text = problems_at(side, offset, &place);
    bool word = walk_is_word(side->editor.buffer, offset);
    close_popup();

    if (text) {
        open_popup(side, text, place, of_mouse);
    }

    if (word) {
        walk_word(side->editor.buffer, offset, &popup.word.start, &popup.word.end);
        popup.side = side;
        popup.of_mouse = of_mouse;
        popup.asking = server_describe(app.server, side->path, offset, described);
    }

    if (!text && !popup.asking && !of_mouse) {
        open_note("No information found.");
    }
}

void go_to_problem(bool forward) {
    size_t count;
    const Problem *problems = server_problems(app.server, app.side->path, &count);
    size_t head = app.side->editor.selections[0].head;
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
    editor_select(&app.side->editor, found->start, found->start);
    scroll_to_cursor(&app.side->view, &app.side->editor, REVEAL_CENTER);
    Match place;
    char *text = problems_at(app.side, found->start, &place);
    open_popup(app.side, text, place, false);
}

void draw_open_popup(Frame *frame, const Theme *theme) {
    if (popup.text) {
        size_t first = frame->count;
        draw_popup(frame, &popup.side->view, theme, popup_anchor(), popup.text, popup.top);
        frame_move(frame, first, popup.side->x, popup.side->y);
    }
}

void stop_informing(void) {
    free(popup.text);
    memset(&popup, 0, sizeof popup);
}
