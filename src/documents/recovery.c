#include "recovery.h"

#include "editor/text/allocate.h"

#include <inttypes.h>
#include <string.h>

#define HEADER_FORMAT "swan-recovery 1 %" PRId64 " %" PRId64 " %" PRId64 " %d %zu\n"
#define HEADER_SCAN "swan-recovery 1 %" SCNd64 " %" SCNd64 " %" SCNd64 " %d %zu"

enum { MARKED = 1, HALF_WRITTEN = 2 };

bool recovery_load(const char *recovery_path, Recovered *recovered) {
    char *bytes;
    size_t length;
    FileStamp stamp;
    char error[ERROR_LIMIT];
    *recovered = (Recovered){0};

    if (!platform_read(recovery_path, &bytes, &length, &stamp, error)) {
        return false;
    }

    char line[160] = {0};
    const char *end = length > 0 ? memchr(bytes, '\n', length) : NULL;
    size_t line_length = end ? (size_t)(end - bytes) : sizeof line;
    int flags = 0;
    size_t path_length = 0;
    bool valid = line_length < sizeof line;

    if (valid) {
        memcpy(line, bytes, line_length);
        valid = sscanf(line, HEADER_SCAN, &recovered->stamp.file, &recovered->stamp.size, &recovered->stamp.modified,
                       &flags, &path_length) == 5;
    }

    if (!valid || path_length > length - line_length - 1) {
        free(bytes);
        *recovered = (Recovered){0};
        return false;
    }

    size_t start = line_length + 1;

    if (path_length > 0) {
        recovered->path = allocate(path_length + 1);
        memcpy(recovered->path, bytes + start, path_length);
        recovered->path[path_length] = 0;
    }

    start += path_length;
    recovered->byte_order_mark = flags & MARKED;
    recovered->half_written = flags & HALF_WRITTEN;
    recovered->length = length - start;
    memmove(bytes, bytes + start, recovered->length);
    recovered->bytes = bytes;

    return true;
}

RecoveryJob *recovery_job_new(const char *recovery_path, const char *path, FileStamp stamp, bool byte_order_mark,
                              const Buffer *text, uint64_t revision, bool half_written) {
    int flags = (byte_order_mark ? MARKED : 0) | (half_written ? HALF_WRITTEN : 0);
    size_t path_length = path ? strlen(path) : 0;
    size_t recovery_size = strlen(recovery_path) + 1;
    RecoveryJob *job = allocate(sizeof *job);
    *job = (RecoveryJob){
        .recovery_path = allocate(recovery_size),
        .header = allocate(160 + path_length),
        .text = buffer_copy(text),
        .revision = revision,
        .half_written = half_written,
    };
    memcpy(job->recovery_path, recovery_path, recovery_size);
    int written = snprintf(job->header, 160, HEADER_FORMAT, stamp.file, stamp.size, stamp.modified, flags, path_length);
    job->header_length = (size_t)written + path_length;

    if (path) {
        memcpy(job->header + written, path, path_length);
    }

    return job;
}

void recovery_job_free(RecoveryJob *job) {
    buffer_free(job->text);
    free(job->recovery_path);
    free(job->header);
    free(job);
}

void recovery_job_run(void *context) {
    RecoveryJob *job = context;
    FileStamp stamp;
    char error[ERROR_LIMIT];
    double start = platform_time();
    WriteKind kind = job->half_written ? WRITE_COPY : WRITE_RECOVERY;
    job->succeeded =
        platform_write(job->recovery_path, kind, job->header, job->header_length, job->text, &stamp, error);
    job->seconds = platform_time() - start;
}
