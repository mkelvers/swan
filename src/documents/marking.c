#include "marking.h"

#include "editor/text/allocate.h"
#include "git/committed.h"
#include "tabs.h"

#include <string.h>

// Reading a larger text after each key would keep a processor busy.
#define SIZE_LIMIT ((size_t)16 * 1024 * 1024)

typedef struct {
    Buffer *text; // NULL if the last commit doesn't have the file.
    Endings endings;
    bool known; // False if there may be another commit since.
} Committed;

static struct {
    char *path; // NULL if the current tab has no marks.
    uint64_t revision;
    Committed committed;
    bool outdated;
    LineChange *list;
    size_t count;
    uint64_t version;
    bool ready;
} marks;

// Only the background uses this while `running` is true.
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
    marks.version++;
}

static void forget_committed(Committed *committed) {
    buffer_free(committed->text);
    *committed = (Committed){0};
}

static Buffer *read_committed(const char *path, Endings *endings) {
    char *text;
    size_t length;

    if (!committed_text(path, &text, &length, endings)) {
        return NULL;
    }

    if (length > SIZE_LIMIT) {
        free(text);
        return NULL;
    }

    if (length >= 3 && memcmp(text, "\xEF\xBB\xBF", 3) == 0) {
        length -= 3;
        memmove(text, text + 3, length);
    }

    return buffer_new(text, length);
}

static LineChange *compare(const Buffer *old, Endings endings, const Buffer *now, size_t *count, bool *converted) {
    size_t old_length = buffer_length(old);
    size_t length = buffer_length(now);
    char *old_text = allocate(old_length);
    char *text = allocate(length);
    buffer_read(old, 0, old_length, old_text);
    buffer_read(now, 0, length, text);
    *converted = converts_endings(endings, text, length);
    length = *converted ? unify_endings(text, length) : length;
    LineChange *list = lines_compare(old_text, old_length, text, length, count);
    free(old_text);
    free(text);

    return list;
}

static void find_marks(void *context) {
    if (buffer_length(job.text) > SIZE_LIMIT) {
        return;
    }

    if (!job.committed.known) {
        job.committed = (Committed){.known = true};
        job.committed.text = read_committed(job.path, &job.committed.endings);
    }

    if (job.committed.text) {
        bool converted;
        job.list = compare(job.committed.text, job.committed.endings, job.text, &job.count, &converted);
    }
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
        marks.ready = true;

        // There may be another commit since.
        if (marks.outdated) {
            job.committed.known = false;
        }

        forget_committed(&marks.committed);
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
    job.committed = marks.committed.known ? marks.committed : (Committed){0};
    job.committed.text = job.committed.text ? buffer_copy(job.committed.text) : NULL;
    job.list = NULL;
    job.count = 0;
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
    marks.ready = false;
    marks.revision = revision;

    if (path) {
        start();
    }
}

void refresh_marks(void) {
    if (marks.path) {
        marks.committed.known = false;
        marks.outdated = job.running;
        start();
    }
}

Marks visible_marks(void) {
    follow_text();

    return (Marks){.list = marks.list,
                   .count = marks.count,
                   .old = marks.committed.text,
                   .endings = marks.committed.endings,
                   .version = marks.version,
                   .ready = marks.ready};
}

LineChange *compare_with(const Buffer *old, Endings endings, size_t *count, bool *converted) {
    const Buffer *text = app.left.editor.buffer;
    *count = 0;
    *converted = false;

    return buffer_length(text) <= SIZE_LIMIT ? compare(old, endings, text, count, converted) : NULL;
}

void stop_marking(void) {
    forget_list();
    forget_committed(&marks.committed);
    free(marks.path);
    memset(&marks, 0, sizeof marks);
}
