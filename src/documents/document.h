#pragma once

#include "platform/platform.h"
#include "recovery.h"

typedef struct {
    char *bytes;
    size_t length;
    FileStamp stamp;
    bool byte_order_mark;
} LoadedFile;
// The caller frees the bytes.
bool document_load(const char *path, LoadedFile *file, char error[ERROR_LIMIT]);
typedef struct {
    char *path;
    Buffer *text;
    bool byte_order_mark;
    uint64_t revision;
    RecoveryJob *copy; // Makes the text safe before the save writes into a file that has other names. NULL for others.
    FileStamp stamp;
    bool succeeded;
    char error[ERROR_LIMIT];
} SaveJob;
SaveJob *save_job_new(const char *path, const Buffer *text, bool byte_order_mark, uint64_t revision);
void save_job_free(SaveJob *job);
// Runs in the background. Make and free the job on the main thread.
void save_job_run(void *job);
