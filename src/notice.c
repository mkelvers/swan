#include "notice.h"

#include "editor/text/allocate.h"
#include "sides.h"
#include "view/popup.h"
#include "view/scroll.h"

#include <string.h>

enum { FAILURE_LIMIT = 16 };

static const char mark[] = "●";

static struct {
    float done;
    char *failures[FAILURE_LIMIT];
    size_t failure_count;
    Note note;
    bool pointed;
} notice;

static void update(void) {
    note_free(&notice.note);

    for (size_t i = 0; i < notice.failure_count; i++) {
        if (i > 0) {
            note_add(&notice.note, "\n", 1, 0);
        }

        note_add(&notice.note, notice.failures[i], strlen(notice.failures[i]), 0);
    }

    platform_redraw();
}

void show_progress(float done) {
    notice.done = done;
    platform_redraw();
}

void show_failure(const char *name, const char *problem) {
    size_t size = strlen(name) + strlen(problem) + sizeof ": ";
    char *text = allocate(size);
    snprintf(text, size, "%s: %s", name, problem);

    for (size_t i = 0; i < notice.failure_count; i++) {
        if (strcmp(notice.failures[i], text) == 0) {
            free(text);
            return;
        }
    }

    if (notice.failure_count == FAILURE_LIMIT) {
        free(notice.failures[0]);
        memmove(notice.failures, notice.failures + 1, --notice.failure_count * sizeof *notice.failures);
    }

    notice.failures[notice.failure_count++] = text;
    update();
}

void hide_failures(const char *name) {
    size_t length = strlen(name);
    size_t kept = 0;

    for (size_t i = 0; i < notice.failure_count; i++) {
        char *failure = notice.failures[i];

        if (strncmp(failure, name, length) == 0 && failure[length] == ':') {
            free(failure);
        } else {
            notice.failures[kept++] = failure;
        }
    }

    notice.failure_count = kept;
    notice.pointed = notice.pointed && kept > 0;
    update();
}

static View whole_window(void) {
    View view = app.left.view;
    view.width = app.width;
    view.height = app.height;

    return view;
}

// Next to the scrollbar.
static Box mark_box(const View *view) {
    const float margin = 8;
    float cell = view->font.cell_width;
    float line = view->font.line_height;

    return (Box){view_snap(view, (double)(view->width - SCROLLBAR_WIDTH - margin - cell)),
                 view_snap(view, (double)(view->height - margin - line)), cell, line};
}

bool over_notice(float x, float y) {
    const float around = 8;
    View view = whole_window();
    Box box = mark_box(&view);
    box = (Box){box.x - around, box.y - around, box.width + 2 * around, box.height + 2 * around};

    return notice.failure_count > 0 && inside(box, x, y);
}

static void point(bool pointed) {
    if (pointed != notice.pointed) {
        notice.pointed = pointed;
        platform_redraw();
    }
}

void move_over_notice(float x, float y) {
    point(over_notice(x, y));
}

void leave_notice(void) {
    point(false);
}

void click_notice(void) {
    for (size_t i = 0; i < notice.failure_count; i++) {
        free(notice.failures[i]);
    }

    notice.failure_count = 0;
    notice.pointed = false;
    update();
}

void draw_notice(Frame *frame, const Theme *theme) {
    View view = whole_window();

    if (notice.done > 0) {
        frame_rectangle(frame, 0, 0, view_snap(&view, (double)(view.width * notice.done)), 2, theme->accent);
    }

    if (notice.failure_count == 0) {
        return;
    }

    Box box = mark_box(&view);
    frame_character(frame, box.x, box.y, box.width, box.height, theme->error, mark, strlen(mark));

    if (notice.pointed) {
        draw_popup(frame, &view, theme, box, &notice.note, 0, (Match){0});
    }
}

void stop_notice(void) {
    click_notice();
    memset(&notice, 0, sizeof notice);
}
