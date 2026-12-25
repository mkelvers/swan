#pragma once

#include "platform.h"

// What a recovery file holds: the unsaved text and the file it belongs to.
typedef struct {
    char *path; // NULL when the document was never saved.
    FileStamp stamp;
    bool byte_order_mark;
    char *bytes;
    size_t length;
} Recovered;

bool recovery_load(const char *recovery_path, Recovered *recovered);

typedef struct {
    char *recovery_path;
    char *header;
    size_t header_length;
    Buffer *text;
    uint64_t revision;
    double seconds;
    bool succeeded;
} RecoveryJob;

RecoveryJob *recovery_job_new(const char *recovery_path, const char *path, FileStamp stamp, bool byte_order_mark,
                              const Buffer *text, uint64_t revision);
void recovery_job_free(RecoveryJob *job);

// Does the writing. Runs on a background thread.
void recovery_job_run(void *job);
