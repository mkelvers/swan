#include "linking.h"

#include "definitions.h"
#include "editor/text/allocate.h"
#include "editor/text/walk.h"
#include "sides.h"

#include <string.h>

enum { NAME_REACH = 1024 };

static struct {
    Match place;
    bool pointing;
    char *path; // NULL until the server answers, and also after it if the link leads nowhere.
    Position start;
    Position end;
} pointed;

static bool in_string(size_t offset) {
    return syntax_kind_at(app.left.syntax, offset) == KIND_STRING;
}

static bool is_mark(size_t offset) {
    char byte;

    return buffer_read(app.left.editor.buffer, offset, 1, &byte) == 1 && strchr("\"'`<>", byte);
}

// The name of a file has signs between its words, and leads there as a whole.
static bool string_around(size_t offset, Match *place) {
    const Buffer *buffer = app.left.editor.buffer;
    size_t line = buffer_line_at(buffer, offset);
    size_t first = buffer_line_start(buffer, line);
    size_t last = buffer_line_end(buffer, line);
    first = offset - first > NAME_REACH ? offset - NAME_REACH : first;
    last = last - offset > NAME_REACH ? offset + NAME_REACH : last;
    *place = (Match){offset, offset};

    while (place->start > first && in_string(place->start - 1) && !is_mark(place->start - 1)) {
        place->start--;
    }

    while (place->end < last && in_string(place->end) && !is_mark(place->end)) {
        place->end++;
    }

    return place->end > offset;
}

bool link_around(size_t offset, Match *place) {
    const Buffer *buffer = app.left.editor.buffer;

    if (in_string(offset)) {
        return string_around(offset, place);
    }

    if (!walk_is_word(buffer, offset)) {
        return false;
    }

    walk_word(buffer, offset, &place->start, &place->end);

    return true;
}

static void link_found(const char *path, Position start, Position end) {
    if (pointed.pointing && path) {
        free(pointed.path);
        pointed.path = duplicate(path);
        pointed.start = start;
        pointed.end = end;
        platform_redraw();
    }
}

void point_at_link(size_t offset) {
    Match place;

    if (pointed.pointing && offset >= pointed.place.start && offset < pointed.place.end) {
        return;
    }

    leave_link();

    if (link_around(offset, &place) && server_find_link(app.server, app.left.path, offset, link_found)) {
        pointed.place = place;
        pointed.pointing = true;
    }
}

void leave_link(void) {
    if (pointed.path) {
        platform_redraw();
    }

    stop_linking();
}

const Match *visible_link(void) {
    return pointed.path ? &pointed.place : NULL;
}

bool follow_link(size_t offset) {
    if (!pointed.path || offset < pointed.place.start || offset >= pointed.place.end) {
        return false;
    }

    // Going there leaves the link, which would free the path.
    char *path = pointed.path;
    pointed.path = NULL;
    go_to_definition(offset, path, pointed.start, pointed.end);
    free(path);

    return true;
}

void stop_linking(void) {
    free(pointed.path);
    memset(&pointed, 0, sizeof pointed);
}
