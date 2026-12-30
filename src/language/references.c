#include "references.h"

#include "documents/document.h"
#include "editor/text/allocate.h"
#include "sides.h"
#include "workspace.h"

#include <stdatomic.h>
#include <string.h>

// A common name in Linux is in 350 MB of files.
enum { LINES_AROUND = 2, FILES_AT_ONCE = 256, TEXT_LIMIT = 64 * 1024 * 1024 };

// It has what it works with to itself.
typedef struct {
    Listing *list;
    Reference *places; // Those in the same file share its path.
    size_t count;
    char *path; // Of the file that the server was asked from.
    FileStamp stamp;
    Buffer *text;
    size_t text_kept; // For the colors.
    void (*ready)(Listing *list);
    atomic_bool cancelled;
} Job;

typedef struct {
    const Reference *places;
    size_t count;
    Buffer *text; // NULL if it can't be read.
    char *error;
} File;

typedef struct {
    const Job *job;
    File *files;
} Reading;

static Job *latest; // The one that somebody waits for.

static size_t last_line(const Buffer *text) {
    size_t last = buffer_line_count(text) - 1;
    bool empty = last > 0 && buffer_line_start(text, last) == buffer_line_end(text, last);

    return empty ? last - 1 : last;
}

static size_t line_of(const Reference *place, size_t last) {
    return place->start.line < last ? place->start.line : last;
}

static void add_code(Listing *list, size_t source, const Buffer *text, size_t line, const Reference *places,
                     size_t count) {
    size_t shown = listing_add_code(list, source, line, (ListedLine){.number = line + 1, .strong = count > 0},
                                    (Target){source, line, count > 0});

    if (count == 0) {
        return;
    }

    size_t start = buffer_line_start(text, line);
    size_t length = buffer_line_end(text, line) - start;

    for (size_t i = 0; i < count; i++) {
        size_t from = position_offset(text, places[i].start);
        size_t to = position_offset(text, places[i].end);
        from = from < start ? start : from > start + length ? start + length : from;
        to = to > start + length ? start + length : to;

        if (to > from) {
            listing_add_use(list, (Use){shown + from - start, shown + to - start});
        }
    }
}

static void add_places(Listing *list, size_t source, const Buffer *text, const Reference *places, size_t count) {
    size_t last = last_line(text);
    size_t next = 0;
    bool first = true;

    for (size_t i = 0; i < count;) {
        size_t line = line_of(&places[i], last);
        size_t from = line > LINES_AROUND ? line - LINES_AROUND : 0;

        if (!first && from > next) {
            listing_add_gap(list);
        }

        next = first || from > next ? from : next;
        first = false;

        for (size_t end = line + LINES_AROUND; next <= end && next <= last; next++) {
            size_t here = 0;

            while (i + here < count && line_of(&places[i + here], last) == next) {
                here++;
            }

            add_code(list, source, text, next, places + i, here);
            i += here;
            end = here > 0 ? next + LINES_AROUND : end;
        }
    }
}

static void add_unreadable(Listing *list, size_t source, const Reference *places, size_t count, const char *error) {
    for (size_t i = 0; i < count; i++) {
        size_t line = places[i].start.line;
        listing_add_line(list, (ListedLine){.number = line + 1, .muted = SIZE_MAX, .strong = true},
                         (Target){source, line, true});
        listing_add_words(list, error);
    }
}

static Buffer *current_text(const Job *job) {
    // Only the main thread may share the text of a buffer.
    size_t length = buffer_length(job->text);
    char *bytes = allocate(length);
    buffer_read(job->text, 0, length, bytes);

    return buffer_new(bytes, length);
}

// The server knows the unsaved changes of the file that it was asked from only.
static Buffer *text_of(const Job *job, const char *path, char error[ERROR_LIMIT]) {
    LoadedFile file;

    if (strcmp(path, job->path) == 0) {
        return current_text(job);
    }

    if (!document_load(path, &file, error)) {
        return NULL;
    }

    // A link can lead to that file.
    if (exists(job->stamp) && same_stamp(job->stamp, file.stamp)) {
        free(file.bytes);
        return current_text(job);
    }

    return buffer_new(file.bytes, file.length);
}

static void read_file(void *context, size_t index) {
    const Reading *reading = context;
    File *file = &reading->files[index];

    if (atomic_load(&reading->job->cancelled)) {
        return;
    }

    char error[ERROR_LIMIT];
    file->text = text_of(reading->job, file->places->path, error);
    file->error = file->text ? NULL : duplicate(error);
}

static void add_file(Job *job, const File *file) {
    Listing *list = job->list;
    size_t source = listing_add_source(list, file->places->path, file->text);
    listing_add_name(list, source, LINE_SAME);

    if (file->text) {
        add_places(list, source, file->text, file->places, file->count);
        job->text_kept += buffer_length(file->text);

        if (job->text_kept > TEXT_LIMIT) {
            listing_forget_text(list, source);
        }
    } else {
        add_unreadable(list, source, file->places, file->count, file->error);
    }
}

// How many of the places are in the same file as the first one.
static size_t count_in_file(const Reference *places, size_t count) {
    size_t same = 1;

    while (same < count && places[same].path == places->path) {
        same++;
    }

    return same;
}

static void list_places(void *context) {
    Job *job = context;
    job->stamp = platform_stamp(job->path);
    File files[FILES_AT_ONCE];

    for (size_t next = 0; next < job->count && !atomic_load(&job->cancelled);) {
        size_t count = 0;

        for (; count < FILES_AT_ONCE && next < job->count; next += files[count++].count) {
            const Reference *places = job->places + next;
            files[count] = (File){.places = places, .count = count_in_file(places, job->count - next)};
        }

        platform_each(read_file, &(Reading){job, files}, count);

        for (size_t i = 0; i < count; i++) {
            if (files[i].text || files[i].error) {
                add_file(job, &files[i]);
            }

            free(files[i].error);
        }
    }
}

static void copy_places(Job *job, const Reference *places, size_t count) {
    job->places = allocate(count * sizeof *job->places);

    for (size_t i = 0; i < count; i++) {
        if (places[i].declaration) {
            continue;
        }

        const Reference *last = job->count > 0 ? &job->places[job->count - 1] : NULL;
        Reference place = places[i];
        place.path = last && strcmp(last->path, place.path) == 0 ? last->path : duplicate(place.path);
        job->places[job->count++] = place;
    }
}

static void free_job(Job *job) {
    for (size_t i = 0; i < job->count; i += count_in_file(job->places + i, job->count - i)) {
        free(job->places[i].path);
    }

    free(job->places);
    free(job->path);
    buffer_free(job->text);
    free(job);
}

static void places_listed(void *context) {
    Job *job = context;

    if (latest == job) {
        latest = NULL;
        job->ready(job->list);
    } else {
        listing_free(job->list);
    }

    free_job(job);
}

void list_references(const char *name, const char *path, const Buffer *text, const Reference *places, size_t count,
                     void (*ready)(Listing *list)) {
    forget_reference_list();
    Job *job = allocate(sizeof *job);
    *job = (Job){
        .list = listing_new(LISTING_USES, name, workspace_folder()),
        .path = duplicate(path),
        .text = buffer_copy(text),
        .ready = ready,
    };
    copy_places(job, places, count);
    latest = job;
    platform_background(list_places, places_listed, job);
}

void forget_reference_list(void) {
    if (latest) {
        atomic_store(&latest->cancelled, true);
        latest = NULL;
    }
}
