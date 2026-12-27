#include "marking.h"

#include "editor/text/allocate.h"
#include "git/committed.h"
#include "tabs.h"

#include <string.h>

// Reading a larger text after each key would keep a processor busy.
#define SIZE_LIMIT ((size_t)16 * 1024 * 1024)

typedef struct {
    char *text;
    size_t length;
    bool known; // Whether Git was asked.
    bool there;
} Committed;

static struct {
    char *path; // NULL if the current tab has no marks.
    uint64_t revision;
    Committed committed;
    bool outdated;
    LineChange *list;
    size_t count;
} marks;

// Only one at a time. It has what it works with to itself.
static struct {
    bool running;
    char *path;
    uint64_t revision;
    Buffer *text;
    Committed committed;
    LineChange *list;
    size_t count;
} job;

static void forget_list(void) {
    free(marks.list);
    marks.list = NULL;
    marks.count = 0;
}

static void forget_committed(Committed *committed) {
    free(committed->text);
    *committed = (Committed){0};
}

static void find_marks(void *context) {
    size_t length = buffer_length(job.text);

    if (length > SIZE_LIMIT) {
        return;
    }

    if (!job.committed.known) {
        job.committed.there = committed_text(job.path, &job.committed.text, &job.committed.length);
        job.committed.known = true;
    }

    if (!job.committed.there || job.committed.length > SIZE_LIMIT) {
        return;
    }

    static const char byte_order_mark[] = "\xEF\xBB\xBF";
    const char *old = job.committed.text;
    size_t old_length = job.committed.length;

    if (old_length >= 3 && memcmp(old, byte_order_mark, 3) == 0) {
        old += 3;
        old_length -= 3;
    }

    char *text = allocate(length);
    buffer_read(job.text, 0, length, text);
    job.list = lines_compare(old, old_length, text, length, &job.count);
    free(text);
}

static void start(void);

static void show_marks(void *context) {
    job.running = false;
    buffer_free(job.text);
    bool fits = marks.path && strcmp(marks.path, job.path) == 0;
    free(job.path);

    if (fits) {
        forget_list();
        marks.list = job.list;
        marks.count = job.count;

        // There may be another commit since.
        if (marks.outdated) {
            forget_committed(&job.committed);
        }

        marks.committed = job.committed;
        platform_redraw();
    } else {
        free(job.list);
        forget_committed(&job.committed);
    }

    if (marks.path && (!fits || marks.outdated || marks.revision != job.revision)) {
        start();
    }
}

static void start(void) {
    if (job.running) {
        return;
    }

    job.running = true;
    job.path = duplicate(marks.path);
    job.revision = marks.revision;
    job.text = buffer_copy(app.left.editor.buffer);
    job.committed = marks.committed;
    job.list = NULL;
    job.count = 0;
    marks.committed = (Committed){0};
    marks.outdated = false;
    platform_background(find_marks, show_marks, NULL);
}

static void follow_text(void) {
    const char *path = current_tab() ? app.left.path : NULL;
    uint64_t revision = app.left.editor.revision;

    if (path && marks.path && strcmp(path, marks.path) == 0) {
        if (marks.revision != revision) {
            marks.revision = revision;
            start();
        }

        return;
    }

    forget_list();
    forget_committed(&marks.committed);
    free(marks.path);
    marks.path = path ? duplicate(path) : NULL;
    marks.revision = revision;

    if (path) {
        start();
    }
}

void refresh_marks(void) {
    if (marks.path) {
        forget_committed(&marks.committed);
        marks.outdated = job.running;
        start();
    }
}

const LineChange *visible_marks(size_t *count) {
    follow_text();
    *count = marks.count;

    return marks.list;
}

void stop_marking(void) {
    forget_list();
    forget_committed(&marks.committed);
    free(marks.path);
    memset(&marks, 0, sizeof marks);
}
