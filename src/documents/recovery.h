#pragma once

#include "platform/platform.h"

typedef struct {
    char *path;
    FileStamp stamp;
    bool byte_order_mark;
    bool half_written; // The file may be, because this was a copy for a save.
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
    bool half_written;
    double seconds;
    bool succeeded;
} RecoveryJob;
RecoveryJob *recovery_job_new(const char *recovery_path, const char *path, FileStamp stamp, bool byte_order_mark,
                              const Buffer *text, uint64_t revision, bool half_written);
void recovery_job_free(RecoveryJob *job);
void recovery_job_run(void *job);
