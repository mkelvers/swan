#include "uses.h"

#include "editor/text/allocate.h"
#include "editor/text/walk.h"
#include "sides.h"

#include <string.h>

#define REST_SECONDS 0.075

static struct {
    bool wanted;
    bool asked;
    size_t start; // The word that they are the uses of.
    size_t end;
    uint64_t revision;
    double changed;
    bool ticking;
    Use *list;
    size_t count;
} uses;

void clear_uses(void) {
    if (uses.count > 0) {
        platform_redraw();
    }

    free(uses.list);
    uses.list = NULL;
    uses.count = 0;
    uses.wanted = false;
    uses.asked = false;
}

static bool word_at_cursor(size_t *start, size_t *end) {
    const Buffer *buffer = app.left.editor.buffer;
    size_t from = selection_start(&app.left.editor.selections[0]);
    size_t to = selection_end(&app.left.editor.selections[0]);

    if (from == to && from > 0 && !walk_is_word(buffer, from)) {
        from = walk_previous(buffer, from);
    }

    if (!walk_is_word(buffer, from)) {
        return false;
    }

    walk_word(buffer, from, start, end);

    return to <= *end;
}

static void uses_found(const Use *found, size_t count) {
    if (uses.asked && count > 0) {
        free(uses.list);
        uses.list = memcpy(allocate(count * sizeof *found), found, count * sizeof *found);
        uses.count = count;
        platform_redraw();
    }
}

static void uses_tick(void *unused) {
    (void)unused;
    double left = uses.changed + REST_SECONDS - platform_time();
    uses.ticking = uses.wanted && left > 0;

    if (uses.ticking) {
        platform_after(left, uses_tick, NULL);
    } else if (uses.wanted && !uses.asked) {
        uses.asked = server_find_uses(app.server, app.left.path, uses.start, uses_found);
    }
}

void update_uses(void) {
    size_t start;
    size_t end;
    uint64_t revision = app.left.editor.revision;
    bool found = word_at_cursor(&start, &end);

    if (found && uses.wanted && uses.start == start && uses.end == end && uses.revision == revision) {
        return;
    }

    clear_uses();

    if (!found) {
        return;
    }

    uses.wanted = true;
    uses.start = start;
    uses.end = end;
    uses.revision = revision;
    uses.changed = platform_time();

    if (!uses.ticking) {
        uses.ticking = true;
        platform_after(REST_SECONDS, uses_tick, NULL);
    }
}

const Use *visible_uses(size_t *count) {
    *count = uses.count;

    return uses.list;
}

void stop_uses(void) {
    free(uses.list);
    memset(&uses, 0, sizeof uses);
}
