#include "notice.h"

#include "editor/text/allocate.h"
#include "sides.h"
#include "view/popup.h"
#include "view/scroll.h"

#include <string.h>

enum { FAILURE_LIMIT = 16 };

static const char mark[] = "●";

typedef struct {
    char *name;
    char *problem;
} Failure;

static struct {
    float done[PROGRESS_KINDS];
    Failure failures[FAILURE_LIMIT];
    size_t failure_count;
    Note note;
    bool pointed;
} notice;

static void free_failure(Failure *failure) {
    free(failure->name);
    free(failure->problem);
}

static void add_text(const char *text) {
    note_add(&notice.note, text, strlen(text), 0);
}

static bool same_problem(size_t one, size_t other) {
    return strcmp(notice.failures[one].problem, notice.failures[other].problem) == 0;
}

static bool is_told(size_t index) {
    for (size_t i = 0; i < index; i++) {
        if (same_problem(i, index)) {
            return true;
        }
    }

    return false;
}

// A website that refuses fails many languages for one long reason, and the popup has no room to repeat it.
static void update(void) {
    note_free(&notice.note);

    for (size_t i = 0; i < notice.failure_count; i++) {
        if (is_told(i)) {
            continue;
        }

        add_text(i > 0 ? "\n" : "");
        add_text(notice.failures[i].name);

        for (size_t j = i + 1; j < notice.failure_count; j++) {
            if (same_problem(i, j)) {
                add_text(", ");
                add_text(notice.failures[j].name);
            }
        }

        add_text(": ");
        add_text(notice.failures[i].problem);
    }

    platform_redraw();
}

void show_progress(Progress what, float done) {
    notice.done[what] = done;
    platform_redraw();
}

void show_failure(const char *name, const char *problem) {
    for (size_t i = 0; i < notice.failure_count; i++) {
        if (strcmp(notice.failures[i].name, name) == 0 && strcmp(notice.failures[i].problem, problem) == 0) {
            return;
        }
    }

    if (notice.failure_count == FAILURE_LIMIT) {
        free_failure(&notice.failures[0]);
        memmove(notice.failures, notice.failures + 1, --notice.failure_count * sizeof *notice.failures);
    }

    notice.failures[notice.failure_count++] = (Failure){duplicate(name), duplicate(problem)};
    update();
}

void hide_failures(const char *name) {
    size_t kept = 0;

    for (size_t i = 0; i < notice.failure_count; i++) {
        Failure *failure = &notice.failures[i];

        if (strcmp(failure->name, name) == 0) {
            free_failure(failure);
        } else {
            notice.failures[kept++] = *failure;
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
        free_failure(&notice.failures[i]);
    }

    notice.failure_count = 0;
    notice.pointed = false;
    update();
}

void draw_notice(Frame *frame, const Theme *theme) {
    View view = whole_window();

    for (size_t i = 0; i < PROGRESS_KINDS; i++) {
        if (notice.done[i] > 0) {
            frame_rectangle(frame, 0, 0, view_snap(&view, (double)(view.width * notice.done[i])), 2, theme->accent);
        }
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
