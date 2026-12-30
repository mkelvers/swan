#include "changes.h"

#include "editor/text/allocate.h"
#include "git/lines.h"
#include "opening.h"
#include "tabs.h"
#include "workspace.h"

#include <string.h>

enum { LINES_AROUND = 3 };

// For all files of a list together.
#define TOTAL_LIMIT ((size_t)64 * 1024 * 1024)
// Git looks at as much of a file to tell whether it is text.
#define LOOKED_AT 8000

typedef struct {
    char *path;
    Buffer *text;
} Unsaved;

// Only the background uses this while `running` is true.
static struct {
    bool running;
    bool opening;
    Since since;
    char *folder;
    Unsaved *unsaved;
    size_t unsaved_count;
    CompareResult result;
    Listing *list;
    double took;
} job;

static struct {
    bool opening; // Somebody asked for a list that isn't there yet.
    Since since;
    bool outdated;
    bool planned;
    double rested; // When Git may run again without a pause.
    uint64_t tab;  // The tab with a list that was in sight last, or 0.
} state;

static size_t count_lines(const Buffer *text) {
    size_t count = buffer_line_count(text);

    // The line break at the end of a file doesn't start a line.
    return buffer_line_start(text, count - 1) == buffer_length(text) ? count - 1 : count;
}

static bool is_text(const char *bytes, size_t length) {
    return length == 0 || !memchr(bytes, 0, length < LOOKED_AT ? length : LOOKED_AT);
}

static char *copy_text(const Buffer *text, size_t *length) {
    *length = buffer_length(text);
    char *bytes = allocate(*length);
    buffer_read(text, 0, *length, bytes);

    return bytes;
}

// Reads the text with its unsaved changes. Returns false if the list shouldn't show it. The caller frees the bytes.
static bool read_text(const char *path, char **bytes, size_t *length) {
    char *composed = platform_compose(path);
    const Buffer *unsaved = NULL;

    for (size_t i = 0; i < job.unsaved_count; i++) {
        unsaved = strcmp(job.unsaved[i].path, composed) == 0 ? job.unsaved[i].text : unsaved;
    }

    free(composed);

    if (unsaved) {
        *bytes = buffer_length(unsaved) <= COMPARED_LIMIT ? copy_text(unsaved, length) : NULL;
        return *bytes;
    }

    LoadedFile file;
    char error[ERROR_LIMIT];

    if (platform_stamp(path).size > (int64_t)COMPARED_LIMIT || !document_load(path, &file, error)) {
        return false;
    }

    *bytes = file.bytes;
    *length = file.length;

    return true;
}

typedef struct {
    size_t source; // What a click on the lines opens, or NOWHERE.
    size_t old_source;
    size_t new_source;
    size_t line_count; // Of the new text.
} Sources;

static void add_same(Listing *list, const Sources *sources, size_t line, size_t end) {
    for (; line < end; line++) {
        listing_add_code(list, sources->new_source, line, (ListedLine){.number = line + 1},
                         (Target){sources->source, line, false});
    }
}

static void add_change(Listing *list, const Sources *sources, const LineChange *change) {
    // With no lines after them, removed lines lead to the end of the file.
    size_t next = change->start < sources->line_count || change->start == 0 ? change->start : sources->line_count - 1;

    for (size_t i = 0; i < change->old_count; i++) {
        listing_add_code(list, sources->old_source, change->old_start + i, (ListedLine){.state = LINE_REMOVED},
                         (Target){sources->source, next, i == 0});
    }

    for (size_t i = 0; i < change->count; i++) {
        size_t line = change->start + i;
        listing_add_code(list, sources->new_source, line, (ListedLine){.number = line + 1, .state = LINE_ADDED},
                         (Target){sources->source, line, i == 0 && change->old_count == 0});
    }
}

static void add_lines(Listing *list, const Sources *sources, const LineChange *changes, size_t count) {
    size_t shown = 0; // The lines before this one are in the list, or left out.

    for (size_t i = 0; i < count; i++) {
        const LineChange *change = &changes[i];
        size_t start = change->start > LINES_AROUND ? change->start - LINES_AROUND : 0;

        if (i > 0 && start > shown) {
            listing_add_gap(list);
        }

        add_same(list, sources, start > shown ? start : shown, change->start);
        add_change(list, sources, change);
        shown = change->start + change->count;
        size_t end = shown + LINES_AROUND;
        end = end > sources->line_count ? sources->line_count : end;
        end = i + 1 < count && end > changes[i + 1].start ? changes[i + 1].start : end;
        add_same(list, sources, shown, end);
        shown = end > shown ? end : shown;
    }
}

static void add_file(Listing *list, ComparedFile *file, size_t *total) {
    LineState look = file->gone ? LINE_REMOVED : file->old.there ? LINE_CHANGED : LINE_ADDED;
    char *text = NULL;
    size_t length = 0;
    bool readable = !file->opaque && (file->gone || read_text(file->path, &text, &length));
    readable = readable && length + file->old.length <= TOTAL_LIMIT - *total && is_text(text, length) &&
               is_text(file->old.text, file->old.length);

    if (!readable) {
        free(text);
        listing_add_name(list, listing_add_source(list, file->path, NULL, (FileStamp){0}), look);
        return;
    }

    *total += length + file->old.length;
    bool converts = text && converts_endings(file->endings, text, length);
    // Only for comparing, because the editor shows what is on the disk.
    char *unified = converts ? memcpy(allocate(length), text, length) : NULL;
    size_t unified_length = converts ? unify_endings(unified, length) : length;
    const char *now_text = unified ? unified : text ? text : "";
    size_t count;
    LineChange *changes = lines_compare(file->old.text ? file->old.text : "", file->old.length, now_text,
                                        unified_length, &count);
    free(unified);
    Buffer *now = buffer_new(text, length);
    Sources sources = {.line_count = count_lines(now)};
    sources.new_source = listing_add_source(list, file->path, now, (FileStamp){0});
    Buffer *old = buffer_new(file->old.text, file->old.length);
    sources.old_source = listing_add_source(list, file->path, old, (FileStamp){0});
    file->old.text = NULL;
    sources.source = file->gone ? NOWHERE : sources.new_source;
    listing_add_name(list, sources.new_source, look);
    add_lines(list, &sources, changes, count);
    free(changes);
}

static void find_changes(void *context) {
    // Measured here, because the main thread can be busy when the list is ready.
    double start = platform_time();
    Comparison comparison;
    job.result = compare_files(job.folder, job.since, &comparison);

    if (job.result == COMPARED) {
        char name[256];
        snprintf(name, sizeof name, comparison.branch ? "Changes since %s" : "Changes", comparison.branch);
        job.list = listing_new(job.since == SINCE_BRANCH ? LISTING_BRANCH_CHANGES : LISTING_CHANGES, name, job.folder);
        size_t total = 0;

        for (size_t i = 0; i < comparison.count; i++) {
            add_file(job.list, &comparison.files[i], &total);
        }

        listing_finish(job.list);
    }

    comparison_free(&comparison);
    job.took = platform_time() - start;
}

static bool lists_changes(const Listing *list) {
    return list && listing_kind(list) != LISTING_USES;
}

// Returns the workspace, or else the folder of the current file. The caller frees it. NULL if there is neither.
static char *folder_to_compare(void) {
    if (workspace_folder()) {
        return duplicate(workspace_folder());
    }

    if (lists_changes(current_listing())) {
        return duplicate(listing_folder(current_listing()));
    }

    if (!current_tab() || !app.left.path) {
        return NULL;
    }

    char *folder = duplicate(app.left.path);
    char *name = strrchr(folder, '/');
    name[name == folder] = 0;

    return folder;
}

static void copy_unsaved(void) {
    job.unsaved = allocate(tab_count() * sizeof *job.unsaved);
    job.unsaved_count = 0;

    for (size_t i = 0; i < tab_count(); i++) {
        const Side *side = side_of(tab_at(i));

        if (side->path && is_modified(tab_at(i))) {
            job.unsaved[job.unsaved_count++] =
                (Unsaved){platform_compose(side->path), buffer_copy(side->editor.buffer)};
        }
    }
}

static void tell_failure(CompareResult result) {
    if (result == NO_MAIN_BRANCH) {
        tell("Couldn’t find the main branch",
             "This repository has no branch called main or master that this one comes from.");
    } else if (result == NO_COPY) {
        tell("Couldn’t list the changes", "Swan couldn’t make a temporary copy. The disk may be full.");
    } else {
        tell("Couldn’t list the changes", "This folder isn’t in a Git repository, or Git couldn’t read it.");
    }
}

static void show_found(void *context);

static void start(void) {
    if (job.running) {
        return;
    }

    char *folder = state.opening ? folder_to_compare() : NULL;
    const Listing *shown = current_listing();

    if (!state.opening && lists_changes(shown)) {
        folder = duplicate(listing_folder(shown));
        state.since = listing_kind(shown) == LISTING_BRANCH_CHANGES ? SINCE_BRANCH : SINCE_COMMIT;
    }

    job.opening = state.opening;
    state.opening = false;
    state.outdated = false;

    if (!folder) {
        if (job.opening) {
            tell_failure(NO_REPOSITORY);
        }

        return;
    }

    job.running = true;
    job.since = state.since;
    job.folder = folder;
    job.list = NULL;
    copy_unsaved();
    platform_background(find_changes, show_found, NULL);
}

static void start_as_planned(void *context) {
    state.planned = false;

    if (state.outdated) {
        start();
    }
}

static void plan(void) {
    double wait = state.rested - platform_time();
    state.outdated = true;

    if (job.running || state.planned) {
        return;
    }

    if (wait <= 0) {
        start();
    } else {
        state.planned = true;
        platform_after(wait, start_as_planned, NULL);
    }
}

static bool is_shown(const Listing *list) {
    const Listing *shown = current_listing();

    return shown && listing_kind(shown) == listing_kind(list) &&
           strcmp(listing_folder(shown), listing_folder(list)) == 0;
}

static void show_list(void) {
    char *folder = job.opening ? folder_to_compare() : NULL;
    // Another folder may be open by now.
    bool opens = folder && strcmp(folder, job.folder) == 0;
    free(folder);

    if (job.list && opens) {
        show_listing(job.list);
        state.tab = current_tab()->id;
    } else if (job.list && is_shown(job.list)) {
        renew_listing(job.list);
    } else {
        listing_free(job.list);

        if (opens && job.result != COMPARED) {
            tell_failure(job.result);
        }
    }
}

static void show_found(void *context) {
    double now = platform_time();
    job.running = false;

    for (size_t i = 0; i < job.unsaved_count; i++) {
        free(job.unsaved[i].path);
        buffer_free(job.unsaved[i].text);
    }

    free(job.unsaved);
    char *folder = job.folder;
    // Git can take long in a large project, and shouldn't be busy all the time.
    state.rested = now + 2 * job.took;
    show_list();
    free(folder);

    if (state.opening) {
        start();
    } else if (state.outdated) {
        plan();
    }
}

void show_changes(Since since) {
    state.opening = true;
    state.since = since;
    start();
}

void refresh_changes(void) {
    if (lists_changes(current_listing())) {
        plan();
    }
}

void follow_changes(void) {
    uint64_t tab = lists_changes(current_listing()) ? current_tab()->id : 0;

    if (tab != state.tab) {
        state.tab = tab;
        refresh_changes();
    }
}

void stop_changes(void) {
    memset(&state, 0, sizeof state);
}
