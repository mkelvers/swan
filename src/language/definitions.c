#include "definitions.h"

#include "blinking.h"
#include "editor/text/allocate.h"
#include "editor/text/walk.h"
#include "information.h"
#include "previewing.h"
#include "searching.h"
#include "view/scroll.h"

#include <string.h>

#define VISIT_LIMIT 100

typedef struct {
    char *path;
    Position position;
} Visit;

// A name that was followed, or its definition.
typedef struct {
    const Side *side;
    Match place;
} Mark;

static struct {
    Side *side;
    size_t offset;
    size_t from; // Where going back returns to.
    Mark marks[MARK_LIMIT];
    size_t mark_count;
    Visit visits[VISIT_LIMIT];
    size_t visit_count;
} definition;

void clear_marks(void) {
    if (definition.mark_count > 0) {
        definition.mark_count = 0;
        platform_redraw();
    }
}

void mark_word(const Side *side, size_t offset) {
    Mark mark = {.side = side};

    if (walk_is_word(side->editor.buffer, offset)) {
        walk_word(side->editor.buffer, offset, &mark.place.start, &mark.place.end);
        definition.marks[definition.mark_count++] = mark;
    }
}

size_t marks_on(const Side *side, Match marks[MARK_LIMIT]) {
    size_t count = 0;

    for (size_t i = 0; i < definition.mark_count; i++) {
        if (definition.marks[i].side == side) {
            marks[count++] = definition.marks[i].place;
        }
    }

    return count;
}

void forget_visits(bool of_left) {
    size_t kept = 0;

    for (size_t i = 0; i < definition.visit_count; i++) {
        if (!of_left && is_on_left(definition.visits[i].path)) {
            definition.visits[kept++] = definition.visits[i];
        } else {
            free(definition.visits[i].path);
        }
    }

    definition.visit_count = kept;
}

void tell_unreadable(const char *path, const char *error) {
    size_t size = strlen(path) + strlen(error) + sizeof "Couldn’t open “”.\n\n";
    char *note = allocate(size);
    snprintf(note, size, "Couldn’t open “%s”.\n\n%s", path, error);
    open_note(note);
    free(note);
}

// Another file opens on the right, so that nothing is ever shown twice.
static bool go_to(const char *path, Position position) {
    Side *side = is_on_left(path) ? &app.left : &app.right;
    char error[ERROR_LIMIT];

    if (!on_screen(path) && !load_right(path, error)) {
        tell_unreadable(path, error);
        return false;
    }

    close_popup();
    focus_side(side);
    leave_find_field();
    size_t offset = position_offset(side->editor.buffer, position);
    editor_select(&side->editor, offset, offset);
    scroll_to_cursor(&side->view, &side->editor, REVEAL_CENTER);
    restart_blink();
    platform_redraw();

    return true;
}

void go_to_new(const char *path, Position position) {
    const Side *from = definition.side;
    Visit here = {duplicate(from->path), position_at(from->editor.buffer, definition.from)};

    if (!go_to(path, position)) {
        free(here.path);
        return;
    }

    clear_marks();
    mark_word(app.side, app.side->editor.selections[0].head);

    // The right side may have gone from there to another file.
    if (from->path && strcmp(from->path, here.path) == 0) {
        mark_word(from, definition.offset);
    }

    if (definition.visit_count == VISIT_LIMIT) {
        free(definition.visits[0].path);
        memmove(definition.visits, definition.visits + 1, --definition.visit_count * sizeof *definition.visits);
    }

    definition.visits[definition.visit_count++] = here;
}

// Some servers answer a keyword, such as static in C, with the name that it belongs to.
static bool is_there_already(const char *path, Position position) {
    const Side *side = definition.side;
    const Buffer *text = side->editor.buffer;

    if (is_on_left(path) ? side != &app.left : strcmp(path, side->path) != 0) {
        return false;
    }

    size_t offset = position_offset(text, position);
    bool keyword = syntax_kind_at(side->syntax, definition.offset) == KIND_KEYWORD;
    Match word;
    walk_word(text, definition.offset, &word.start, &word.end);

    return (offset >= word.start && offset < word.end) ||
           (keyword && buffer_line_at(text, offset) == buffer_line_at(text, definition.offset));
}

static void defined(const char *path, Position position) {
    if (!path) {
        open_note_at(definition.side, definition.offset, "No definition found.");
    } else if (is_there_already(path, position)) {
        open_note_at(definition.side, definition.offset, "This is the definition.");
    } else if (on_screen(path)) {
        go_to_new(path, position);
    } else {
        open_preview(definition.side, definition.offset, path, position);
    }
}

void define_at(size_t offset, size_t from) {
    definition.side = app.side;
    definition.offset = offset;
    definition.from = from;

    if (!server_define(app.server, app.side->path, offset, defined)) {
        open_note_at(app.side, offset, "No definition found.");
    }
}

void go_back(void) {
    if (definition.visit_count > 0) {
        Visit visit = definition.visits[--definition.visit_count];
        go_to(visit.path, visit.position);
        free(visit.path);
    }
}

void stop_defining(void) {
    forget_visits(true);
    memset(&definition, 0, sizeof definition);
}
