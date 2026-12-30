#include "changing.h"

#include "documents/following.h"
#include "documents/opening.h"
#include "editor/text/allocate.h"
#include "naming.h"
#include "platform/platform.h"
#include "sidebar.h"
#include "sides.h"

#include <stdint.h>
#include <string.h>

#define SAVING_SECONDS 0.05

// A file that is made has no path before, and one that is deleted has none after.
typedef struct {
    char *before;
    char *after;
    char *trash; // Where it is while it has no path.
} FileChange;
typedef struct Batch {
    FileChange *changes;
    size_t count;
    bool undoing;
    bool again; // It was done before.
    bool pasting; // The clipboard is of no use afterwards.
    bool permanent; // Its files are deleted for good, so it can't be undone.
    struct Batch *next;
} Batch;
typedef struct {
    Batch *batch;
    char **sources;
    char (*errors)[ERROR_LIMIT]; // Empty for those that succeeded.
    uintptr_t session;
} CopyJob;
typedef struct {
    Batch *batch;
    Followers *followers; // Found while the files are still there.
    char (*errors)[ERROR_LIMIT]; // Empty for those that succeeded.
    size_t place;
    uintptr_t session;
} DeleteJob;
typedef struct {
    size_t count;
    char title[ERROR_LIMIT];
    char detail[2048];
} Failures;

static struct {
    // Each leads to the one before it.
    Batch *done;
    Batch *undone;
    Batch *waiting; // For a file that is being saved.
    uintptr_t session;
} history;

static Batch *new_batch(size_t limit) {
    Batch *batch = allocate(sizeof *batch);
    *batch = (Batch){.changes = allocate(limit * sizeof(FileChange))};

    return batch;
}

static void free_change(FileChange *change) {
    free(change->before);
    free(change->after);
    free(change->trash);
}

static void free_batch(Batch *batch) {
    for (size_t i = 0; batch && i < batch->count; i++) {
        free_change(&batch->changes[i]);
    }

    if (batch) {
        free(batch->changes);
        free(batch);
    }
}

static void free_batches(Batch **first) {
    while (*first) {
        Batch *batch = *first;
        *first = batch->next;
        free_batch(batch);
    }
}

static void push(Batch **first, Batch *batch) {
    batch->next = *first;
    *first = batch;
}

static Batch *pop(Batch **first) {
    Batch *batch = *first;
    *first = batch->next;
    batch->next = NULL;

    return batch;
}

static void add_failure(Failures *failures, const char *what, const char *path, const char *error) {
    size_t used = strlen(failures->detail);

    if (failures->count == 0) {
        snprintf(failures->title, sizeof failures->title, "Couldn’t %s “%.150s”", what, name_of(path));
        snprintf(failures->detail, sizeof failures->detail, "%s", error);
    } else {
        snprintf(failures->detail + used, sizeof failures->detail - used, "\n\n%s: %s", name_of(path), error);
    }

    failures->count++;
}

static void tell_failures(const Failures *failures) {
    if (failures->count > 0) {
        tell(failures->title, failures->detail);
    }
}

static const char *source_of(const Batch *batch, const FileChange *change) {
    return batch->undoing ? change->after : change->before;
}

static const char *target_of(const Batch *batch, const FileChange *change) {
    return batch->undoing ? change->before : change->after;
}

static const char *describe(const char *from, const char *to) {
    if (!to) {
        return "delete";
    }

    if (!from) {
        return "bring back";
    }

    return name_of(from) - from == name_of(to) - to && strncmp(from, to, (size_t)(name_of(from) - from)) == 0
               ? "rename"
               : "move";
}

static bool apply(FileChange *change, const char *from, const char *to, char error[ERROR_LIMIT]) {
    if (!from) {
        bool returned = platform_rename(change->trash, to, error);

        if (returned) {
            free(change->trash);
            change->trash = NULL;
            add_to_sidebar(to);
        }

        return returned;
    }

    Followers followers = find_followers(from);
    bool applied = to ? platform_rename(from, to, error) : platform_trash(from, &change->trash, error);

    if (applied && to) {
        move_followers(&followers, to);
        move_in_sidebar(from, to);
    } else if (applied) {
        close_followers(&followers);
    }

    free_followers(&followers);

    return applied;
}

static bool is_being_saved(const Batch *batch) {
    bool saving = false;

    for (size_t i = 0; !saving && i < batch->count; i++) {
        const char *from = source_of(batch, &batch->changes[i]);

        if (from) {
            Followers followers = find_followers(from);
            saving = any_follower_saving(&followers);
            free_followers(&followers);
        }
    }

    return saving;
}

static bool may_delete(const Batch *batch) {
    static const char *const buttons[] = {"Delete", "Cancel"};
    const char **names = allocate(batch->count * sizeof *names);
    size_t count = 0;
    size_t unsaved = 0;

    for (size_t i = 0; i < batch->count; i++) {
        const char *from = source_of(batch, &batch->changes[i]);

        if (from && !target_of(batch, &batch->changes[i])) {
            Followers followers = find_followers(from);
            unsaved += count_unsaved_followers(&followers);
            free_followers(&followers);
            names[count++] = name_of(from);
        }
    }

    char title[ERROR_LIMIT];
    char detail[ERROR_LIMIT];
    const char *how = batch->permanent ? "permanently " : "";

    if (count == 1) {
        snprintf(title, sizeof title, "Are you sure you want to %sdelete “%.150s”?", how, names[0]);
    } else {
        snprintf(title, sizeof title, "Are you sure you want to %sdelete %zu items?", how, count);
    }

    snprintf(detail, sizeof detail, "%s%s%s", unsaved > 0 ? "Unsaved changes will be lost." : "",
             unsaved > 0 && batch->permanent ? " " : "", batch->permanent ? "This cannot be undone." : "");

    // What was already done once can be done again, so only what would be lost is worth a question.
    bool asks = count > 0 && (unsaved > 0 || !batch->again);
    bool may = !asks || ask_about(title, names, count, detail, buttons, 2) == 0;
    free(names);

    return may;
}

static void show_targets(const Batch *batch, size_t place) {
    const char **paths = allocate(batch->count * sizeof *paths);
    size_t count = 0;

    for (size_t i = 0; i < batch->count; i++) {
        const char *to = target_of(batch, &batch->changes[i]);

        if (to) {
            paths[count++] = to;
        }
    }

    if (count > 0) {
        show_in_sidebar(paths, count);
    } else {
        select_place(place);
    }

    free(paths);
}

static void apply_all(Batch *batch, Failures *failures) {
    size_t count = batch->count;
    batch->count = 0;

    // What failed can't be undone, so it is left out from now on. Undoing goes through them backwards.
    for (size_t i = 0; i < count; i++) {
        size_t index = batch->undoing ? count - 1 - i : i;
        FileChange *change = &batch->changes[index];
        const char *from = source_of(batch, change);
        const char *to = target_of(batch, change);
        char error[ERROR_LIMIT] = "";

        if (!apply(change, from, to, error)) {
            add_failure(failures, describe(from, to), from ? from : to, error);
            free_change(change);
            *change = (FileChange){0};
        }
    }

    const char **gone = allocate(count * sizeof *gone);
    size_t gone_count = 0;

    for (size_t i = 0; i < count; i++) {
        FileChange *change = &batch->changes[i];

        if (change->before || change->after) {
            if (!target_of(batch, change)) {
                gone[gone_count++] = source_of(batch, change);
            }

            batch->changes[batch->count++] = *change;
        }
    }

    if (gone_count > 0) {
        remove_from_sidebar(gone, gone_count);
    }

    free(gone);
}

// What was just done can't be followed by what was undone before it.
static void remember(Batch *batch) {
    if (batch->count == 0) {
        free_batch(batch);
        return;
    }

    if (!batch->again) {
        free_batches(&history.undone);
    }

    batch->again = true;
    push(batch->undoing ? &history.undone : &history.done, batch);
}

static void delete_in_background(void *context) {
    DeleteJob *job = context;

    for (size_t i = 0; i < job->batch->count; i++) {
        if (platform_erase(job->batch->changes[i].before, job->errors[i])) {
            job->errors[i][0] = 0;
        }
    }
}

static void deleted(void *context) {
    DeleteJob *job = context;
    size_t count = job->batch->count;
    const char **gone = allocate(count * sizeof *gone);
    size_t gone_count = 0;
    size_t selected = selected_place();
    Failures failures = {0};

    // Whoever has gone on typing or selected something else keeps it.
    bool stayed = in_sidebar() && !is_naming() && (selected == job->place || selected == SIZE_MAX);

    for (size_t i = 0; i < count; i++) {
        if (job->errors[i][0]) {
            add_failure(&failures, "delete", job->batch->changes[i].before, job->errors[i]);
        } else {
            close_followers(&job->followers[i]);
            gone[gone_count++] = job->batch->changes[i].before;
        }

        free_followers(&job->followers[i]);
    }

    if (job->session == history.session) {
        remove_from_sidebar(gone, gone_count);
        sidebar_changed();

        if (gone_count > 0 && stayed) {
            select_place(job->place);
        }
    }

    free(gone);
    free_batch(job->batch);
    free(job->followers);
    free(job->errors);
    free(job);
    tell_failures(&failures);
}

// Takes the batch. A large folder can take long.
static void start_deleting(Batch *batch) {
    DeleteJob *job = allocate(sizeof *job);
    *job = (DeleteJob){batch, allocate(batch->count * sizeof *job->followers),
                       allocate(batch->count * sizeof *job->errors), selected_place(), history.session};

    for (size_t i = 0; i < batch->count; i++) {
        job->followers[i] = find_followers(batch->changes[i].before);
    }

    free_batches(&history.undone);
    platform_background(delete_in_background, deleted, job);
}

static bool run(Batch *batch);

static void run_waiting(void *session) {
    if ((uintptr_t)session == history.session && history.waiting) {
        Batch *batch = history.waiting;
        history.waiting = NULL;
        run(batch);
    }
}

// Takes the batch. Returns false if nothing came of it.
static bool run(Batch *batch) {
    // The save would bring the file back to its old path.
    if (is_being_saved(batch)) {
        history.waiting = batch;
        platform_after(SAVING_SECONDS, run_waiting, (void *)history.session);
        return true;
    }

    uintptr_t session = history.session;
    bool may = may_delete(batch);

    // Another workspace can open while the question does.
    if (!may || session != history.session) {
        if (batch->again && session == history.session) {
            push(batch->undoing ? &history.done : &history.undone, batch);
        } else {
            free_batch(batch);
        }

        return false;
    }

    if (batch->permanent) {
        start_deleting(batch);
        return true;
    }

    size_t place = selected_place();
    Failures failures = {0};
    apply_all(batch, &failures);
    sidebar_changed();
    bool changed = batch->count > 0;

    if (changed) {
        show_targets(batch, place);
    }

    if (changed && failures.count == 0 && batch->pasting) {
        platform_copy_files(NULL, 0, false);
    }

    batch->pasting = false;
    remember(batch);
    tell_failures(&failures);

    return changed;
}

static bool start(Batch *batch) {
    if (history.waiting) {
        free_batch(batch);
        return false;
    }

    return run(batch);
}

static bool make(const char *path, bool (*new)(const char *path, char error[ERROR_LIMIT])) {
    char error[ERROR_LIMIT];
    Failures failures = {0};

    if (!new(path, error)) {
        add_failure(&failures, "create", path, error);
        tell_failures(&failures);
        return false;
    }

    Batch *batch = new_batch(1);
    batch->changes[batch->count++] = (FileChange){.after = duplicate(path)};
    add_to_sidebar(path);
    sidebar_changed();
    show_targets(batch, SIZE_MAX);
    remember(batch);

    return true;
}

bool make_file(const char *path) {
    return make(path, platform_new_file);
}

bool make_folder(const char *path) {
    return make(path, platform_new_folder);
}

bool change_name(const char *from, const char *to) {
    Batch *batch = new_batch(1);
    batch->changes[batch->count++] = (FileChange){.before = duplicate(from), .after = duplicate(to)};

    return start(batch);
}

void delete_files(char *const *paths, size_t count) {
    Batch *batch = new_batch(count);
    batch->permanent = true;

    for (size_t i = 0; i < count; i++) {
        batch->changes[batch->count++] = (FileChange){.before = duplicate(paths[i])};
    }

    start(batch);
}

static size_t stem_of(const char *name, bool folder) {
    const char *dot = folder ? NULL : strrchr(name, '.');

    return dot && dot > name ? (size_t)(dot - name) : strlen(name);
}

// Without what an earlier copy added, so that a copy of "a copy" is "a copy 2".
static size_t without_copy(const char *name, size_t stem) {
    static const char suffix[] = " copy";
    size_t length = stem;

    while (length > 0 && name[length - 1] >= '0' && name[length - 1] <= '9') {
        length--;
    }

    length = length < stem && length > 0 && name[length - 1] == ' ' ? length - 1 : stem;
    size_t added = sizeof suffix - 1;

    return length > added && strncmp(name + length - added, suffix, added) == 0 ? length - added : stem;
}

static bool is_free(const Batch *batch, const char *path) {
    for (size_t i = 0; i < batch->count; i++) {
        if (strcmp(batch->changes[i].after, path) == 0) {
            return false;
        }
    }

    return !exists(platform_stamp(path));
}

// A path in the folder that neither the disk nor the batch has yet.
static char *free_path(const Batch *batch, const char *source, const char *folder) {
    const char *name = name_of(source);
    char *path = path_in_folder(folder, name);
    size_t stem = stem_of(name, platform_is_folder(source));
    size_t kept = without_copy(name, stem);
    size_t size = strlen(name) + 40;
    char *other = allocate(size);

    for (unsigned number = 1; !is_free(batch, path); number++) {
        char counted[24] = "";

        if (number > 1) {
            snprintf(counted, sizeof counted, " %u", number);
        }

        snprintf(other, size, "%.*s copy%s%s", (int)kept, name, counted, name + stem);
        free(path);
        path = path_in_folder(folder, other);
    }

    free(other);

    return path;
}

// The paths can differ and still lead to the same folder.
static bool goes_into_itself(const char *source, const char *folder) {
    char *place = real_place(source);
    char *real = platform_resolve(folder);
    bool inside_itself = rest_of_path(place, real ? real : folder);
    free(place);
    free(real);

    return inside_itself;
}

static bool is_in(const char *source, const char *folder) {
    char *own = folder_of(source);
    bool same = strcmp(own, folder) == 0;
    free(own);

    return same;
}

static Batch *plan_moves(char *const *paths, size_t count, const char *folder, Failures *failures) {
    Batch *batch = new_batch(count);

    for (size_t i = 0; i < count; i++) {
        if (is_in(paths[i], folder)) {
            continue;
        }

        if (goes_into_itself(paths[i], folder)) {
            add_failure(failures, "move", paths[i], "A folder can’t go into itself.");
            continue;
        }

        char *path = free_path(batch, paths[i], folder);
        batch->changes[batch->count++] = (FileChange){.before = duplicate(paths[i]), .after = path};
    }

    return batch;
}

static void move_all(char *const *paths, size_t count, const char *folder, bool pasting) {
    Failures failures = {0};
    Batch *batch = plan_moves(paths, count, folder, &failures);
    batch->pasting = pasting && failures.count == 0;
    tell_failures(&failures);

    if (batch->count > 0) {
        start(batch);
    } else {
        free_batch(batch);
    }
}

void move_files(char *const *paths, size_t count, const char *folder) {
    move_all(paths, count, folder, false);
}

static void copy_in_background(void *context) {
    CopyJob *job = context;

    for (size_t i = 0; i < job->batch->count; i++) {
        if (platform_duplicate(job->sources[i], job->batch->changes[i].after, job->errors[i])) {
            job->errors[i][0] = 0;
        }
    }
}

static void copied(void *context) {
    CopyJob *job = context;
    Batch *batch = job->batch;
    size_t count = batch->count;
    Failures failures = {0};
    batch->count = 0;

    for (size_t i = 0; i < count; i++) {
        if (job->errors[i][0]) {
            add_failure(&failures, "copy", job->sources[i], job->errors[i]);
            free_change(&batch->changes[i]);
        } else {
            batch->changes[batch->count++] = batch->changes[i];
        }
    }

    free_paths(job->sources, count);
    free(job->errors);
    bool current = job->session == history.session;
    free(job);

    // They belong to a workspace that is gone.
    if (!current) {
        free_batch(batch);
        return;
    }

    for (size_t i = 0; i < batch->count; i++) {
        add_to_sidebar(batch->changes[i].after);
    }

    sidebar_changed();

    // Whoever has gone on typing keeps the cursor.
    if (batch->count > 0 && in_sidebar() && !is_naming()) {
        show_targets(batch, SIZE_MAX);
    }

    remember(batch);
    tell_failures(&failures);
}

// Takes the batch, which has a change for each source.
static void start_copying(Batch *batch, char **sources) {
    CopyJob *job = allocate(sizeof *job);
    *job = (CopyJob){batch, sources, allocate(batch->count * sizeof *job->errors), history.session};
    stay_in_sidebar();
    platform_background(copy_in_background, copied, job);
}

void copy_files(char *const *paths, size_t count, const char *folder) {
    Failures failures = {0};
    Batch *batch = new_batch(count);
    char **sources = allocate(count * sizeof *sources);

    for (size_t i = 0; i < count; i++) {
        if (goes_into_itself(paths[i], folder)) {
            add_failure(&failures, "copy", paths[i], "A folder can’t go into itself.");
            continue;
        }

        sources[batch->count] = duplicate(paths[i]);
        char *path = free_path(batch, paths[i], folder);
        batch->changes[batch->count++] = (FileChange){.after = path};
    }

    start_copying(batch, sources);
    tell_failures(&failures);
}

void duplicate_files(char *const *paths, size_t count) {
    Batch *batch = new_batch(count);
    char **sources = allocate(count * sizeof *sources);

    for (size_t i = 0; i < count; i++) {
        char *folder = folder_of(paths[i]);
        sources[i] = duplicate(paths[i]);
        char *path = free_path(batch, paths[i], folder);
        batch->changes[batch->count++] = (FileChange){.after = path};
        free(folder);
    }

    start_copying(batch, sources);
}

void paste_files(const char *folder) {
    size_t count;
    bool cut;
    char **paths = platform_paste_files(&count, &cut);
    char *target = duplicate(folder);

    // The folder that was copied is often still selected.
    for (size_t i = 0; paths && i < count; i++) {
        if (strcmp(paths[i], folder) == 0) {
            free(target);
            target = folder_of(folder);
            break;
        }
    }

    if (paths && cut) {
        move_all(paths, count, target, true);
    } else if (paths) {
        copy_files(paths, count, target);
    }

    if (paths) {
        free_paths(paths, count);
    }

    free(target);
}

bool can_undo_change(void) {
    return history.done && !history.waiting;
}

bool can_redo_change(void) {
    return history.undone && !history.waiting;
}

void undo_change(void) {
    if (can_undo_change()) {
        Batch *batch = pop(&history.done);
        batch->undoing = true;
        run(batch);
    }
}

void redo_change(void) {
    if (can_redo_change()) {
        Batch *batch = pop(&history.undone);
        batch->undoing = false;
        run(batch);
    }
}

void forget_changes(void) {
    history.session++;
    free_batches(&history.done);
    free_batches(&history.undone);
    free_batches(&history.waiting);
}
