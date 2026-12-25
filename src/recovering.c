#include "recovering.h"

#include "files/recovery.h"
#include "opening.h"
#include "saving.h"
#include "sides.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    bool scheduled;
    bool running;
    bool on_disk;
    uint64_t revision;
    double seconds;
    char *orphan;
} recovery;

void drop_recovery(void) {
    const char *path = platform_recovery_path();

    if (path && recovery.on_disk && !recovery.running) {
        platform_delete(path);
        recovery.on_disk = false;
        recovery.revision = 0;
    }
}

static void recovery_done(void *context) {
    RecoveryJob *job = context;
    recovery.running = false;
    recovery.seconds = job->seconds;

    if (job->succeeded) {
        recovery.on_disk = true;
        recovery.revision = job->revision;
    }

    // The work recovered from an earlier crash is now safe in this run's file.
    if (job->succeeded && recovery.orphan) {
        platform_delete(recovery.orphan);
        free(recovery.orphan);
        recovery.orphan = NULL;
    }

    recovery_job_free(job);

    if (!is_modified()) {
        drop_recovery();
    } else if (recovery.revision != app.left.editor.revision) {
        schedule_recovery();
    }
}

static void write_recovery(void *unused) {
    (void)unused;
    recovery.scheduled = false;
    const char *path = platform_recovery_path();
    bool needed = is_modified() && recovery.revision != app.left.editor.revision;

    if (!path || !needed || recovery.running) {
        return;
    }

    recovery.running = true;
    RecoveryJob *job = recovery_job_new(path, app.left.path, app.left.stamp, has_byte_order_mark(),
                                        app.left.editor.buffer, app.left.editor.revision);
    platform_background(recovery_job_run, recovery_done, job);
}

void schedule_recovery(void) {
    if (recovery.scheduled || recovery.running) {
        return;
    }

    // Large files take a while to write, so they are written less often.
    double delay = recovery.seconds * 10;
    recovery.scheduled = true;
    platform_after(delay > 1 ? delay : 1, write_recovery, NULL);
}

bool restore_orphan(void) {
    char *orphan = platform_recovery_orphan();
    Recovered recovered;

    if (!orphan) {
        return false;
    }

    if (!recovery_load(orphan, &recovered)) {
        free(orphan);
        return false;
    }

    static const char *const buttons[] = {"Restore", "Not Now", "Delete"};
    const char *name = recovered.path ? name_of(recovered.path) : "Untitled";
    char title[ERROR_LIMIT];
    snprintf(title, sizeof title, "Restore unsaved changes to “%.150s”?", name);
    int answer = platform_ask(title, "Swan closed before they were saved.", buttons, 3);

    if (answer != 0) {
        if (answer == 2) {
            platform_delete(orphan);
        }

        free(recovered.path);
        free(recovered.bytes);
        free(orphan);
        return false;
    }

    set_document(recovered.bytes, recovered.length, recovered.path, recovered.stamp, recovered.byte_order_mark);
    set_unsaved();
    recovery.orphan = orphan;
    platform_title(app.left.path, true);
    schedule_recovery();

    return true;
}

void stop_recovering(void) {
    free(recovery.orphan);
    memset(&recovery, 0, sizeof recovery);
}
