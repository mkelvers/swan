#include "changing.h"

#include "documents/closing.h"
#include "documents/following.h"
#include "documents/opening.h"
#include "documents/paths.h"
#include "documents/saving.h"
#include "editor/text/allocate.h"
#include "naming.h"
#include "notice.h"
#include "platform/platform.h"
#include "sidebar.h"
#include "sides.h"

#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#define SAVING_SECONDS 0.05
#define PROGRESS_SECONDS 0.1

// A file that is made has no path before, and one that is deleted has none after.
typedef struct {
    char *before;
    char *after;
    char *trash;
} FileChange;
typedef struct Batch {
    uint64_t waits_for; // The number of a copy or deletion, or 0.
    FileChange *changes;
    size_t count;
    bool undoing;
    bool done_before;
    bool empties_clipboard;
    bool permanent;
    struct Batch *next;
} Batch;
typedef struct CopyJob {
    uint64_t number;
    char **sources;
    Paths from;
    Paths to; // With the name that each gets if it is free.
    char **copies; // NULL for those that failed.
    atomic_size_t finished; // Only these copies can be read on the main thread before all are done.
    size_t count;
    char *folder; // NULL for the one that each file is in.
    char (*errors)[ERROR_LIMIT];
    uintptr_t session;
    struct CopyJob *next;
} CopyJob;
typedef struct DeleteJob {
    uint64_t number;
    Batch *batch;
    Followers *followers; // Found while the files are still there, as the paths are.
    Paths paths;
    char (*errors)[ERROR_LIMIT];
    size_t place;
    uintptr_t session;
    struct DeleteJob *next;
} DeleteJob;
typedef struct {
    size_t count;
    char title[ERROR_LIMIT];
    char detail[2048];
} Failures;

static struct {
    Batch *done;
    Batch *undone;
    Batch *waiting;
    bool looks_again;
    uintptr_t session;
} history;

static struct {
    size_t jobs;
    uint64_t last_number;
    size_t files;
    atomic_size_t finished;
} working;

static DeleteJob *deletions;
static CopyJob *copies;

bool has_waiting_change(void) {
    return history.waiting;
}

bool is_changing_files(void) {
    return has_waiting_change() || working.jobs > 0;
}

static void show_work(void *context) {
    if (working.jobs > 0) {
        show_progress(PROGRESS_FILES, (float)(working.finished + 1) / (float)(working.files + 1));
        platform_after(PROGRESS_SECONDS, show_work, NULL);
    }
}

static void begin_work(size_t files) {
    working.jobs++;
    working.files += files;
    platform_after(PROGRESS_SECONDS, show_work, NULL);
}

static void end_work(void) {
    if (--working.jobs == 0) {
        working.files = 0;
        working.finished = 0;
        show_progress(PROGRESS_FILES, 0);
        go_on_closing();
    }
}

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

typedef struct {
    uint64_t *list;
    size_t count;
} TabIds;

static TabIds find_tabs_without_file(void) {
    TabIds tabs = {allocate(tab_count() * sizeof *tabs.list), 0};

    for (size_t i = 0; i < tab_count(); i++) {
        const char *path = side_of(tab_at(i))->path;

        if (path && !exists(platform_stamp(path))) {
            tabs.list[tabs.count++] = tab_at(i)->id;
        }
    }

    return tabs;
}

static bool has_follower_at(const Followers *followers, const char *to, const Tab *tab, const char *path) {
    bool found = false;

    for (size_t i = 0; i < followers->count && !found; i++) {
        const Follower *follower = &followers->list[i];
        size_t size = strlen(to) + strlen(follower->rest) + 1;
        char *next = allocate(size);
        snprintf(next, size, "%s%s", to, follower->rest);
        found = follower->tab != tab->id && would_be_same(next, path);
        free(next);
    }

    return found;
}

// Two tabs with one path would save over each other.
static bool any_has_file(const TabIds *without_file, const Followers *followers, const char *to) {
    bool found = false;

    for (size_t i = 0; i < without_file->count && !found; i++) {
        Tab *tab = tab_with(without_file->list[i]);
        const char *path = side_of(tab)->path;
        found = exists(platform_stamp(path)) || has_follower_at(followers, to, tab, path);
    }

    return found;
}

static bool leave_out_those_with_file(TabIds *tabs) {
    size_t count = tabs->count;
    tabs->count = 0;

    for (size_t i = 0; i < count; i++) {
        if (!exists(platform_stamp(side_of(tab_with(tabs->list[i]))->path))) {
            tabs->list[tabs->count++] = tabs->list[i];
        }
    }

    return tabs->count < count;
}

// Only the disk knows which names are the same to it, so it is asked after the move.
static bool move(const char *from, const char *to, const Followers *followers, TabIds *without_file,
                 char error[ERROR_LIMIT]) {
    if (!platform_rename(from, to, error)) {
        return false;
    }

    if (!any_has_file(without_file, followers, to) || !platform_rename(to, from, error)) {
        return true;
    }

    // A file that is still there came from another program.
    if (leave_out_those_with_file(without_file)) {
        return move(from, to, followers, without_file, error);
    }

    snprintf(error, ERROR_LIMIT, "The new name is open in another tab. Close that tab first, or choose another name.");

    return false;
}

static bool apply(FileChange *change, const char *from, const char *to, const Followers *followers,
                  TabIds *without_file, char error[ERROR_LIMIT]) {
    if (!from) {
        bool returned = platform_rename(change->trash, to, error);

        if (returned) {
            free(change->trash);
            change->trash = NULL;
            add_to_sidebar(to);
        }

        return returned;
    }

    bool applied = to ? move(from, to, followers, without_file, error) : platform_trash(from, &change->trash, error);

    if (applied && to) {
        move_followers(followers, to);
        move_in_sidebar(from, to);
    } else if (applied) {
        close_followers(followers);
    }

    return applied;
}

// NULL if nothing is there before the change. The paths stay those of the batch.
static const char **sources_of(const Batch *batch) {
    if (batch->count == 0 || !source_of(batch, &batch->changes[0])) {
        return NULL;
    }

    const char **paths = allocate(batch->count * sizeof *paths);

    for (size_t i = 0; i < batch->count; i++) {
        paths[i] = source_of(batch, &batch->changes[i]);
    }

    return paths;
}

static Followers *followers_of(const Batch *batch) {
    const char **paths = sources_of(batch);
    Followers *followers = paths ? find_followers(paths, batch->count) : NULL;
    free(paths);

    return followers;
}

bool is_being_deleted(const char *path) {
    bool found = false;

    for (const DeleteJob *job = deletions; job && !found; job = job->next) {
        found = is_in_paths(&job->paths, path);
    }

    return found;
}

static Paths paths_of(const Batch *batch, const char *(*path_of)(const Batch *batch, const FileChange *change)) {
    const char **paths = allocate(batch->count * sizeof *paths);

    for (size_t i = 0; i < batch->count; i++) {
        paths[i] = path_of(batch, &batch->changes[i]);
    }

    Paths found = find_paths(paths, batch->count);
    free(paths);

    return found;
}

static Paths paths_being_saved(void) {
    const char **paths = allocate(tab_count() * sizeof *paths);

    for (size_t i = 0; i < tab_count(); i++) {
        paths[i] = is_being_saved(tab_at(i)) ? side_of(tab_at(i))->path : NULL;
    }

    Paths found = find_paths(paths, tab_count());
    free(paths);

    return found;
}

static bool overlap(const Paths *some, const Paths *others) {
    return any_in_paths(some, others) || any_in_paths(others, some);
}

static bool collides_with_copy(const Paths *from, const CopyJob *job) {
    Paths made = find_paths((const char *const *)job->copies, job->finished);
    bool found = overlap(from, &job->from) || overlap(from, &made) || (job->folder && is_in_paths(from, job->folder));
    release_paths(&made);

    return found;
}

// A save would bring the file back to its old path or replace it at its new one, a deletion would take it along, and
// a copy would miss what is gone.
static bool must_wait(Batch *batch, const Followers *followers) {
    for (size_t i = 0; followers && i < batch->count; i++) {
        if (any_follower_saving(&followers[i])) {
            return true;
        }
    }

    Paths saved = paths_being_saved();

    if (!deletions && !copies && saved.count == 0) {
        release_paths(&saved);
        return false;
    }

    Paths from = paths_of(batch, source_of);
    Paths to = paths_of(batch, target_of);
    bool waits = any_in_paths(&saved, &to);

    batch->waits_for = 0;

    for (const DeleteJob *job = deletions; job && !waits; job = job->next) {
        waits = overlap(&to, &job->paths);
        batch->waits_for = waits ? job->number : 0;
    }

    for (const CopyJob *job = copies; job && !waits; job = job->next) {
        waits = collides_with_copy(&from, job);
        batch->waits_for = waits ? job->number : 0;
    }

    release_paths(&saved);
    release_paths(&from);
    release_paths(&to);

    return waits;
}

static bool may_delete(const Batch *batch, const Followers *followers) {
    static const char *const buttons[] = {"Delete", "Cancel"};
    size_t count = batch->count;

    if (count == 0 || target_of(batch, &batch->changes[0])) {
        return true;
    }

    const char **names = allocate(count * sizeof *names);
    size_t unsaved = 0;

    for (size_t i = 0; i < count; i++) {
        names[i] = name_of(source_of(batch, &batch->changes[i]));
        unsaved += count_unsaved_followers(&followers[i]);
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
    bool asks = unsaved > 0 || !batch->done_before;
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

static void apply_all(Batch *batch, const Followers *followers, Failures *failures) {
    size_t count = batch->count;
    TabIds without_file = find_tabs_without_file();
    batch->count = 0;

    // What failed can't be undone, so it is left out from now on. Undoing goes through them backwards.
    for (size_t i = 0; i < count; i++) {
        size_t index = batch->undoing ? count - 1 - i : i;
        FileChange *change = &batch->changes[index];
        const char *from = source_of(batch, change);
        const char *to = target_of(batch, change);
        char error[ERROR_LIMIT] = "";

        if (!apply(change, from, to, followers ? &followers[index] : NULL, &without_file, error)) {
            add_failure(failures, describe(from, to), from ? from : to, error);
            free_change(change);
            *change = (FileChange){0};
        }
    }

    free(without_file.list);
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

static void remember(Batch *batch) {
    if (batch->count == 0) {
        free_batch(batch);
        return;
    }

    if (!batch->done_before) {
        free_batches(&history.undone);
    }

    batch->done_before = true;
    push(batch->undoing ? &history.undone : &history.done, batch);
}

static void delete_in_background(void *context) {
    DeleteJob *job = context;

    for (size_t i = 0; i < job->batch->count; i++) {
        if (platform_erase(job->batch->changes[i].before, job->errors[i])) {
            job->errors[i][0] = 0;
        }

        working.finished++;
    }
}

static void end_deletion(DeleteJob *job) {
    DeleteJob **place = &deletions;

    while (*place != job) {
        place = &(*place)->next;
    }

    *place = job->next;
    free_followers(job->followers, job->batch->count);
    release_paths(&job->paths);
    free_batch(job->batch);
    free(job->errors);
    free(job);
}

static void deleted(void *context) {
    if (wait_for_answer(deleted, context)) {
        return;
    }

    DeleteJob *job = context;
    size_t count = job->batch->count;
    const char **gone = allocate(count * sizeof *gone);
    size_t gone_count = 0;
    size_t selected = selected_place();
    Failures failures = {0};

    bool stayed = in_sidebar() && !is_naming() && (selected == job->place || selected == SIZE_MAX);

    for (size_t i = 0; i < count; i++) {
        if (job->errors[i][0]) {
            add_failure(&failures, "delete", job->batch->changes[i].before, job->errors[i]);
        } else {
            close_followers(&job->followers[i]);
            gone[gone_count++] = job->batch->changes[i].before;
        }
    }

    if (job->session == history.session) {
        remove_from_sidebar(gone, gone_count);
        sidebar_changed();

        if (gone_count > 0 && stayed) {
            select_place(job->place);
        }
    }

    free(gone);
    end_deletion(job);
    tell_failures(&failures);
    save_waiting_tabs();
    end_work();
}

// Takes the batch and the followers.
static void start_deleting(Batch *batch, Followers *followers) {
    DeleteJob *job = allocate(sizeof *job);
    *job = (DeleteJob){++working.last_number,
                       batch,
                       followers,
                       paths_of(batch, source_of),
                       allocate(batch->count * sizeof *job->errors),
                       selected_place(),
                       history.session,
                       deletions};
    deletions = job;
    free_batches(&history.undone);
    begin_work(batch->count);
    platform_background(delete_in_background, deleted, job);
}

static bool run(Batch *batch);

static void run_waiting(void *unused) {
    if (wait_for_answer(run_waiting, unused)) {
        return;
    }

    Batch *waiting = history.waiting;
    history.waiting = NULL;
    history.looks_again = false;

    while (waiting) {
        run(pop(&waiting));
    }

    go_on_closing();
}

// Takes the batch.
static void wait_with(Batch *batch) {
    Batch **last = &history.waiting;

    while (*last) {
        last = &(*last)->next;
    }

    *last = batch;

    // By the time it moves, something else may have been copied.
    if (batch->empties_clipboard) {
        platform_copy_files(NULL, 0, false);
        batch->empties_clipboard = false;
    }

    if (!history.looks_again) {
        history.looks_again = true;
        platform_after(SAVING_SECONDS, run_waiting, NULL);
    }
}

// Takes the batch and the followers. Returns false if nothing came of it.
static bool carry_out(Batch *batch, Followers *followers) {
    size_t count = batch->count;

    if (!may_delete(batch, followers)) {
        free_followers(followers, count);

        if (batch->done_before) {
            push(batch->undoing ? &history.done : &history.undone, batch);
        } else {
            free_batch(batch);
        }

        return false;
    }

    if (batch->permanent) {
        start_deleting(batch, followers);
        return true;
    }

    size_t place = selected_place();
    Failures failures = {0};
    apply_all(batch, followers, &failures);
    free_followers(followers, count);
    sidebar_changed();
    bool changed = batch->count > 0;

    if (changed) {
        show_targets(batch, place);
    }

    if (changed && failures.count == 0 && batch->empties_clipboard) {
        platform_copy_files(NULL, 0, false);
    }

    batch->empties_clipboard = false;
    remember(batch);
    tell_failures(&failures);

    return changed;
}

static bool is_running(uint64_t number) {
    bool found = false;

    for (const DeleteJob *job = deletions; job && !found; job = job->next) {
        found = job->number == number;
    }

    for (const CopyJob *job = copies; job && !found; job = job->next) {
        found = job->number == number;
    }

    return found;
}

// Takes the batch. Returns false if nothing came of it.
static bool run(Batch *batch) {
    // Comparing thousands of paths again and again would hold up the window.
    if (is_running(batch->waits_for)) {
        wait_with(batch);
        return true;
    }

    Followers *followers = followers_of(batch);

    if (must_wait(batch, followers)) {
        free_followers(followers, batch->count);
        wait_with(batch);
        return true;
    }

    return carry_out(batch, followers);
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

    return run(batch);
}

void delete_files(char *const *paths, size_t count) {
    Batch *batch = new_batch(count);
    batch->permanent = true;

    for (size_t i = 0; i < count; i++) {
        batch->changes[batch->count++] = (FileChange){.before = duplicate(paths[i])};
    }

    run(batch);
}

static size_t stem_of(const char *name, bool folder) {
    const char *dot = folder ? NULL : strrchr(name, '.');

    return dot && dot > name ? (size_t)(dot - name) : strlen(name);
}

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
    batch->empties_clipboard = pasting && failures.count == 0;
    tell_failures(&failures);

    if (batch->count > 0) {
        run(batch);
    } else {
        free_batch(batch);
    }
}

void move_files(char *const *paths, size_t count, const char *folder) {
    move_all(paths, count, folder, false);
}

static char *copy_into(const char *folder, const char *source, char error[ERROR_LIMIT]) {
    if (goes_into_itself(source, folder)) {
        snprintf(error, ERROR_LIMIT, "A folder can’t go into itself.");
        return NULL;
    }

    for (;;) {
        char *path = free_path(&(Batch){0}, source, folder);

        if (platform_duplicate(source, path, error)) {
            return path;
        }

        // Another copy can have taken the name in the meantime.
        bool taken = exists(platform_stamp(path));
        free(path);

        if (!taken) {
            return NULL;
        }
    }
}

static void copy_in_background(void *context) {
    CopyJob *job = context;

    for (size_t i = 0; i < job->count; i++) {
        char *folder = job->folder ? duplicate(job->folder) : folder_of(job->sources[i]);
        job->copies[i] = copy_into(folder, job->sources[i], job->errors[i]);
        free(folder);
        job->finished++;
        working.finished++;
    }
}

static void end_copying(CopyJob *job) {
    CopyJob **place = &copies;

    while (*place != job) {
        place = &(*place)->next;
    }

    *place = job->next;
    free_paths(job->sources, job->count);
    release_paths(&job->from);
    release_paths(&job->to);
    free(job->copies);
    free(job->folder);
    free(job->errors);
    free(job);
}

static void copied(void *context) {
    if (wait_for_answer(copied, context)) {
        return;
    }

    CopyJob *job = context;
    Batch *batch = new_batch(job->count);
    Failures failures = {0};

    for (size_t i = 0; i < job->count; i++) {
        if (job->copies[i]) {
            batch->changes[batch->count++] = (FileChange){.after = job->copies[i]};
        } else {
            add_failure(&failures, "copy", job->sources[i], job->errors[i]);
        }
    }

    if (job->session == history.session) {
        show_copies(job->copies, job->count);
        remember(batch);
    } else {
        free_batch(batch);
    }

    end_copying(job);
    tell_failures(&failures);
    end_work();
}

static void copy_when_possible(void *context) {
    CopyJob *job = context;

    for (const DeleteJob *deletion = deletions; deletion; deletion = deletion->next) {
        if (overlap(&job->to, &deletion->paths)) {
            platform_after(SAVING_SECONDS, copy_when_possible, job);
            return;
        }
    }

    platform_background(copy_in_background, copied, job);
}

static Paths paths_in(const char *folder, char *const *sources, size_t count) {
    char **paths = allocate(count * sizeof *paths);

    for (size_t i = 0; i < count; i++) {
        paths[i] = path_in_folder(folder, name_of(sources[i]));
    }

    Paths found = find_paths((const char *const *)paths, count);
    free_paths(paths, count);

    return found;
}

static void start_copying(char *const *paths, size_t count, const char *folder) {
    CopyJob *job = allocate(sizeof *job);
    *job = (CopyJob){.number = ++working.last_number,
                     .sources = allocate(count * sizeof *job->sources),
                     .from = find_paths((const char *const *)paths, count),
                     .to = folder ? paths_in(folder, paths, count) : find_paths((const char *const *)paths, count),
                     .copies = allocate(count * sizeof *job->copies),
                     .count = count,
                     .folder = folder ? duplicate(folder) : NULL,
                     .errors = allocate(count * sizeof *job->errors),
                     .session = history.session,
                     .next = copies};
    copies = job;

    for (size_t i = 0; i < count; i++) {
        job->sources[i] = duplicate(paths[i]);
    }

    stay_in_sidebar();
    begin_work(count);
    copy_when_possible(job);
}

void copy_files(char *const *paths, size_t count, const char *folder) {
    start_copying(paths, count, folder);
}

void duplicate_files(char *const *paths, size_t count) {
    start_copying(paths, count, NULL);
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
    return history.done && !is_changing_files();
}

bool can_redo_change(void) {
    return history.undone && !is_changing_files();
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
    history.looks_again = false;
}
