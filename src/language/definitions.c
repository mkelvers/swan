#include "definitions.h"

#include "blinking.h"
#include "documents/opening.h"
#include "documents/tabs.h"
#include "editor/text/allocate.h"
#include "editor/text/walk.h"
#include "information.h"
#include "linking.h"
#include "searching.h"
#include "sides.h"
#include "uses.h"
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
    Visit visits[VISIT_LIMIT];
    size_t visit_count;
} definition;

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

static bool go_to(const char *path, Position start, Position end) {
    char error[ERROR_LIMIT];

    if (!open_file(path, error)) {
        tell_unreadable(path, error);
        return false;
    }

    leave_link();
    close_popup();
    leave_find_field();
    const Buffer *buffer = app.left.editor.buffer;
    size_t offset = position_offset(buffer, start);
    // Some servers answer with the whole definition instead of its name.
    bool name = end.line == start.line && end.unit > start.unit;
    editor_select(&app.left.editor, offset, name ? position_offset(buffer, end) : offset);
    scroll_to_cursor(&app.left.view, &app.left.editor, REVEAL_CENTER);
    update_uses();
    restart_blink();
    platform_redraw();

    return true;
}

static void go_to_new(const char *path, Position start, Position end) {
    Visit here = {duplicate(app.left.path), position_at(app.left.editor.buffer, definition.from)};

    if (!go_to(path, start, end)) {
        free(here.path);
        return;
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

static void defined(const char *path, Position start, Position end) {
    if (!path) {
        open_note_at(definition.offset, "No definition found.");
    } else if (is_there_already(path, start)) {
        go_to(path, start, end);
    } else {
        go_to_new(path, start, end);
    }
}

void define_at(size_t offset, size_t from) {
    definition.offset = offset;
    definition.from = from;

    if (!server_define(app.server, app.left.path, offset, defined)) {
        open_note_at(offset, "No definition found.");
    }
}

void go_to_definition(size_t offset, const char *path, Position start, Position end) {
    definition.offset = offset;
    definition.from = offset;
    defined(path, start, end);
}

void go_back(void) {
    if (definition.visit_count > 0) {
        Visit visit = definition.visits[--definition.visit_count];
        go_to(visit.path, visit.position, visit.position);
        free(visit.path);
    }
}

void stop_defining(void) {
    forget_visits();
    memset(&definition, 0, sizeof definition);
}
