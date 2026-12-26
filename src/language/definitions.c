#include "definitions.h"

#include "blinking.h"
#include "documents/opening.h"
#include "documents/tabs.h"
#include "editor/text/allocate.h"
#include "editor/text/walk.h"
#include "information.h"
#include "searching.h"
#include "sides.h"
#include "view/scroll.h"

#include <string.h>

#define VISIT_LIMIT 100

typedef struct {
    char *path;
    Position position;
} Visit;

static struct {
    size_t offset;
    size_t from; // Where going back returns to.
    Match marks[2];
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

static void mark_word(size_t offset) {
    const Buffer *buffer = app.left.editor.buffer;

    if (walk_is_word(buffer, offset)) {
        Match *mark = &definition.marks[definition.mark_count++];
        walk_word(buffer, offset, &mark->start, &mark->end);
    }
}

const Match *marks(size_t *count) {
    *count = definition.mark_count;

    return definition.marks;
}

void forget_visits(void) {
    while (definition.visit_count > 0) {
        free(definition.visits[--definition.visit_count].path);
    }
}

static void tell_unreadable(const char *path, const char *error) {
    size_t size = strlen(path) + strlen(error) + sizeof "Couldn’t open “”.\n\n";
    char *note = allocate(size);
    snprintf(note, size, "Couldn’t open “%s”.\n\n%s", path, error);
    open_note(note);
    free(note);
}

static bool go_to(const char *path, Position position) {
    char error[ERROR_LIMIT];

    if (!open_file(path, error)) {
        tell_unreadable(path, error);
        return false;
    }

    close_popup();
    leave_find_field();
    size_t offset = position_offset(app.left.editor.buffer, position);
    editor_select(&app.left.editor, offset, offset);
    scroll_to_cursor(&app.left.view, &app.left.editor, REVEAL_CENTER);
    restart_blink();
    platform_redraw();

    return true;
}

static void go_to_new(const char *path, Position position) {
    const Tab *from = current_tab();
    Visit here = {duplicate(app.left.path), position_at(app.left.editor.buffer, definition.from)};

    if (!go_to(path, position)) {
        free(here.path);
        return;
    }

    clear_marks();
    mark_word(app.left.editor.selections[0].head);

    if (current_tab() == from) {
        mark_word(definition.offset);
    }

    if (definition.visit_count == VISIT_LIMIT) {
        free(definition.visits[0].path);
        memmove(definition.visits, definition.visits + 1, --definition.visit_count * sizeof *definition.visits);
    }

    definition.visits[definition.visit_count++] = here;
}

// Some servers answer a keyword, such as static in C, with the name that it belongs to.
static bool is_there_already(const char *path, Position position) {
    const Buffer *text = app.left.editor.buffer;

    if (tab_of(path) != current_tab()) {
        return false;
    }

    size_t offset = position_offset(text, position);
    bool keyword = syntax_kind_at(app.left.syntax, definition.offset) == KIND_KEYWORD;
    Match word;
    walk_word(text, definition.offset, &word.start, &word.end);

    return (offset >= word.start && offset < word.end) ||
           (keyword && buffer_line_at(text, offset) == buffer_line_at(text, definition.offset));
}

static void defined(const char *path, Position position) {
    if (!path) {
        open_note_at(definition.offset, "No definition found.");
    } else if (is_there_already(path, position)) {
        open_note_at(definition.offset, "This is the definition.");
    } else {
        go_to_new(path, position);
    }
}

void define_at(size_t offset, size_t from) {
    definition.offset = offset;
    definition.from = from;

    if (!server_define(app.server, app.left.path, offset, defined)) {
        open_note_at(offset, "No definition found.");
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
    forget_visits();
    memset(&definition, 0, sizeof definition);
}
