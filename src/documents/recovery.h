#pragma once

#include "platform/platform.h"

typedef struct {
    char *path;
    FileStamp stamp;
    bool byte_order_mark;
    bool half_written; // The file may be, because a save of it didn't finish.
    char *bytes;
    size_t length;
} Recovered;
// The caller frees the path and the bytes. The path is NULL if the text was never saved.
bool recovery_load(const char *recovery_path, Recovered *recovered);
typedef struct {
    char *recovery_path;
    char *header;
    size_t header_length;
    Buffer *text;
    uint64_t revision;
    bool half_written;
    double seconds;
    bool succeeded;
} RecoveryJob;
RecoveryJob *recovery_job_new(const char *recovery_path, const char *path, FileStamp stamp, bool byte_order_mark,
                              const Buffer *text, uint64_t revision, bool half_written);
void recovery_job_free(RecoveryJob *job);
// Runs in the background. Make and free the job on the main thread.
void recovery_job_run(void *job);
