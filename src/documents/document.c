#include "document.h"

#include "editor/text/allocate.h"

#include <string.h>

#define BYTE_ORDER_MARK "\xEF\xBB\xBF"

bool document_load(const char *path, LoadedFile *file, char error[ERROR_LIMIT]) {
    *file = (LoadedFile){0};

    if (!platform_read(path, &file->bytes, &file->length, &file->stamp, error)) {
        return false;
    }

    const unsigned char *bytes = (const unsigned char *)file->bytes;
    bool utf16 = file->length >= 2 && ((bytes[0] == 0xFF && bytes[1] == 0xFE) || (bytes[0] == 0xFE && bytes[1] == 0xFF));

    if (utf16) {
        free(file->bytes);
        *file = (LoadedFile){0};
        snprintf(error, ERROR_LIMIT, "The file is UTF-16. Convert it to UTF-8 first.");
        return false;
    }

    if (file->length >= 3 && memcmp(file->bytes, BYTE_ORDER_MARK, 3) == 0) {
        file->byte_order_mark = true;
        file->length -= 3;
        memmove(file->bytes, file->bytes + 3, file->length);
    }

    return true;
}

SaveJob *save_job_new(const char *path, const Buffer *text, bool byte_order_mark, uint64_t revision) {
    SaveJob *job = allocate(sizeof *job);
    size_t size = strlen(path) + 1;
    *job = (SaveJob){
        .path = allocate(size),
        .text = buffer_copy(text),
        .byte_order_mark = byte_order_mark,
        .revision = revision,
    };
    memcpy(job->path, path, size);

    return job;
}

void save_job_free(SaveJob *job) {
    buffer_free(job->text);
    free(job->path);
    free(job);
}

void save_job_run(void *context) {
    SaveJob *job = context;
    size_t prefix = job->byte_order_mark ? 3 : 0;
    job->succeeded =
        platform_write(job->path, WRITE_DOCUMENT, BYTE_ORDER_MARK, prefix, job->text, &job->stamp, job->error);
}
