#include "recovering.h"

#include "editor/text/allocate.h"
#include "opening.h"
#include "starting.h"

#include <string.h>

typedef struct {
    char *path;
    Recovered work;
} Orphan;

static struct {
    bool scheduled;
    double seconds;
    // The recovery files of closed tabs. Each stays locked until Swan quits, so the next tabs use them again.
    char **spare;
    size_t spare_count;
} recovery;

static void keep_spare(char *path) {
    recovery.spare = reallocate(recovery.spare, (recovery.spare_count + 1) * sizeof(char *));
    recovery.spare[recovery.spare_count++] = path;
}

void drop_recovery(Tab *tab) {
    if (tab->recovery_on_disk && !tab->recovery) {
        platform_delete(tab->recovery_path);
        tab->recovery_on_disk = false;
        tab->recovery_revision = 0;
    }
}

void outdate_recovery(Tab *tab) {
    tab->recovery_moved = tab->recovery;
    tab->recovery_revision = 0;
}

static char *new_place(void) {
    return recovery.spare_count > 0 ? recovery.spare[--recovery.spare_count] : platform_recovery_new();
}

static RecoveryJob *job_for(Tab *tab, const char *place, bool half_written) {
    const Side *side = side_of(tab);

    return recovery_job_new(place, side->path, side->stamp, tab->byte_order_mark, side->editor.buffer,
                            side->editor.revision, half_written);
}

RecoveryJob *copy_for_save(Tab *tab) {
    char *place = new_place();
    RecoveryJob *copy = place ? job_for(tab, place, true) : NULL;
    free(place);

    return copy;
}

void drop_copy(const RecoveryJob *copy) {
    platform_delete(copy->recovery_path);
    keep_spare(duplicate(copy->recovery_path));
}

void forget_recovery(Tab *tab) {
    drop_recovery(tab);

    // While the file is being written, recovery_done does this.
    if (tab->recovery_path && !tab->recovery) {
        keep_spare(tab->recovery_path);
    } else {
        free(tab->recovery_path);
    }

    tab->recovery_path = NULL;
}

void recover_from_copy(Tab *tab, const RecoveryJob *copy) {
    forget_recovery(tab);
    tab->recovery = NULL;
    tab->recovery_path = duplicate(copy->recovery_path);
    tab->recovery_on_disk = true;
    tab->recovery_revision = copy->revision;
    tab->recovery_moved = false;
}

static bool needs_recovery(Tab *tab) {
    return is_modified(tab) && tab->recovery_revision != side_of(tab)->editor.revision;
}

static void recovery_done(void *context) {
    RecoveryJob *job = context;
    Tab *tab = NULL;
    recovery.seconds = job->seconds;

    for (size_t i = 0; i < tab_count(); i++) {
        tab = tab_at(i)->recovery == job ? tab_at(i) : tab;
    }

    if (!tab) {
        drop_copy(job);
        recovery_job_free(job);
        return;
    }

    tab->recovery = NULL;

    if (job->succeeded) {
        tab->recovery_on_disk = true;
        tab->recovery_revision = tab->recovery_moved ? 0 : job->revision;
    }

    tab->recovery_moved = false;

    recovery_job_free(job);

    if (!is_modified(tab)) {
        drop_recovery(tab);
    } else if (needs_recovery(tab)) {
        schedule_recovery();
    }
}

static void write_recovery(void *unused) {
    (void)unused;
    recovery.scheduled = false;

    for (size_t i = 0; i < tab_count(); i++) {
        Tab *tab = tab_at(i);

        if (!needs_recovery(tab) || tab->recovery) {
            continue;
        }

        if (!tab->recovery_path) {
            tab->recovery_path = new_place();
        }

        if (tab->recovery_path) {
            tab->recovery = job_for(tab, tab->recovery_path, tab->half_written);
            platform_background(recovery_job_run, recovery_done, tab->recovery);
        }
    }
}

void schedule_recovery(void) {
    if (recovery.scheduled) {
        return;
    }

    // Large files take a while to write, so they are written less often.
    double delay = recovery.seconds * 10;
    recovery.scheduled = true;
    platform_after(delay > 1 ? delay : 1, write_recovery, NULL);
}

static Orphan *find_orphans(size_t *count) {
    Orphan *orphans = NULL;
    *count = 0;

    for (char *path; (path = platform_recovery_orphan());) {
        Orphan orphan = {.path = path};

        if (recovery_load(path, &orphan.work)) {
            orphans = reallocate(orphans, (*count + 1) * sizeof *orphans);
            orphans[(*count)++] = orphan;
        } else {
            free(path);
        }
    }

    return orphans;
}

static int ask(const Orphan *orphans, size_t count) {
    static const char *const buttons[] = {"Restore", "Not Now", "Delete"};
    const char **names = allocate(count * sizeof *names);
    char title[ERROR_LIMIT];
    const char *detail = "Swan closed before they were saved.";

    for (size_t i = 0; i < count; i++) {
        names[i] = orphans[i].work.path ? name_of(orphans[i].work.path) : "Untitled";

        if (orphans[i].work.half_written) {
            detail = "Swan closed while it was saving, so the disk may have only a part of the text.";
        }
    }

    if (count == 1) {
        snprintf(title, sizeof title, "Restore unsaved changes to “%.150s”?", names[0]);
    } else {
        snprintf(title, sizeof title, "Restore unsaved changes to %zu files?", count);
    }

    int answer = ask_about(title, names, count, detail, buttons, 3);
    free(names);

    return answer;
}

static void restore(Orphan *orphan) {
    Recovered *work = &orphan->work;
    add_tab();
    set_document(work->bytes, work->length, work->path, work->stamp, work->byte_order_mark);

    // The orphan becomes the recovery file of the tab.
    Tab *tab = current_tab();
    tab->saved = 0;
    tab->half_written = work->half_written;
    tab->recovery_path = orphan->path;
    tab->recovery_on_disk = true;
    tab->recovery_revision = app.left.editor.revision;
    update_title();
}

void restore_orphans(void) {
    size_t count;
    Orphan *orphans = find_orphans(&count);
    int answer = count > 0 ? ask(orphans, count) : 1;

    for (size_t i = 0; i < count; i++) {
        if (answer == 0) {
            restore(&orphans[i]);
            continue;
        }

        if (answer == 2) {
            platform_delete(orphans[i].path);
        }

        free(orphans[i].path);
        free(orphans[i].work.path);
        free(orphans[i].work.bytes);
    }

    free(orphans);
}

void stop_recovering(void) {
    for (size_t i = 0; i < recovery.spare_count; i++) {
        free(recovery.spare[i]);
    }

    free(recovery.spare);
    memset(&recovery, 0, sizeof recovery);
}
