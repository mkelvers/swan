#pragma once

#include "platform.h"

// A file as read from disk, ready for an editor.
typedef struct {
    char *bytes;
    size_t length;
    FileStamp stamp;
    // The invisible marker some Windows programs put at the start of UTF-8 files.
    // It is kept out of the text and written back on save.
    bool byte_order_mark;
} LoadedFile;

bool document_load(const char *path, LoadedFile *file, char error[ERROR_LIMIT]);

// A save in progress. It owns its copy of the text, so editing can continue.
typedef struct {
    char *path;
    Buffer *text;
    bool byte_order_mark;
    uint64_t revision;
    FileStamp stamp;
    bool succeeded;
    char error[ERROR_LIMIT];
} SaveJob;

SaveJob *save_job_new(const char *path, const Buffer *text, bool byte_order_mark, uint64_t revision);
void save_job_free(SaveJob *job);

// Does the writing. Runs on a background thread.
void save_job_run(void *job);
