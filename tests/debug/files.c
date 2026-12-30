#include "seam.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

// For what ends with the system call that failed, so that its number is still there.
static void add_reason(Event *event, bool ok, int number, const char *function) {
    if (!ok && number) {
        event_errno(event, number);
    }

    event_lost(event, ok || event->failed, function);
}

static void changed(void) {
    pending.last_change = now_ms();
}

FileStamp seen_platform_stamp(const char *path) {
    Event event = event_begin("file.stamp");
    errno = 0;
    FileStamp stamp = platform_stamp(path);
    add_reason(&event, stamp.file != 0, errno, "platform_stamp");
    json_text(&event.fields, "path", path);
    json_number(&event.fields, "size", (double)stamp.size);
    event_end(&event);

    return stamp;
}

bool seen_platform_is_folder(const char *path) {
    Event event = event_begin("file.is_folder");
    bool folder = platform_is_folder(path);
    json_text(&event.fields, "path", path);
    json_flag(&event.fields, "folder", folder);
    event_end(&event);

    return folder;
}

static char *path_event(const char *kind, const char *name, const char *path, char *result, const char *function) {
    Event event = event_begin(kind);
    event_lost(&event, result, function);
    json_text(&event.fields, name, path);
    json_text(&event.fields, "result", result);
    event_now(&event);

    return result;
}

char *seen_platform_resolve(const char *path) {
    Event event = event_begin("file.resolve");
    errno = 0;
    char *result = platform_resolve(path);
    add_reason(&event, result, errno, "platform_resolve");
    json_text(&event.fields, "path", path);
    json_text(&event.fields, "result", result);
    event_now(&event);

    return result;
}

char *seen_platform_compose(const char *path) {
    return path_event("file.compose", "path", path, platform_compose(path), "platform_compose");
}

char *seen_platform_recovery_new(void) {
    return path_event("recovery.new", "path", NULL, platform_recovery_new(), "platform_recovery_new");
}

char *seen_platform_recovery_orphan(void) {
    char *path = platform_recovery_orphan();
    Event event = event_begin("recovery.orphan");
    json_text(&event.fields, "result", path);
    event_now(&event);

    return path;
}

char *seen_platform_config_folder(void) {
    return path_event("place.config", "path", NULL, platform_config_folder(), "platform_config_folder");
}

char *seen_platform_data_folder(void) {
    return path_event("place.data", "path", NULL, platform_data_folder(), "platform_data_folder");
}

char *seen_platform_temporary_folder(void) {
    return path_event("place.temporary", "path", NULL, platform_temporary_folder(), "platform_temporary_folder");
}

char *seen_platform_resource(const char *name) {
    return path_event("place.resource", "name", name, platform_resource(name), "platform_resource");
}

bool seen_platform_list(const char *path, FolderEntry **entries, size_t *count, char error[ERROR_LIMIT]) {
    Event event = event_begin("file.list");
    bool ok = platform_list(path, entries, count, error);
    json_text(&event.fields, "path", path);

    if (ok) {
        json_number(&event.fields, "entries", (double)*count);
    } else {
        event_failed(&event, error);
    }

    event_end(&event);

    return ok;
}

bool seen_platform_read(const char *path, char **bytes, size_t *length, FileStamp *stamp, char error[ERROR_LIMIT]) {
    Event event = event_begin("file.read");
    bool ok = platform_read(path, bytes, length, stamp, error);
    json_text(&event.fields, "path", path);

    if (ok) {
        json_number(&event.fields, "bytes", (double)*length);
    } else {
        event_failed(&event, error);
    }

    if (ok && records_text) {
        json_bytes(&event.fields, "text", *bytes, *length);
    }

    event_end(&event);

    return ok;
}

bool seen_platform_write(const char *path, WriteKind kind, const char *prefix, size_t prefix_length,
                         const Buffer *text, FileStamp *stamp, char error[ERROR_LIMIT]) {
    Event event = event_begin("file.write");
    bool ok = platform_write(path, kind, prefix, prefix_length, text, stamp, error);
    changed();
    json_text(&event.fields, "path", path);
    json_text(&event.fields, "for", kind == WRITE_DOCUMENT ? "document" : "recovery");
    json_number(&event.fields, "bytes", (double)(prefix_length + buffer_length(text)));

    if (!ok) {
        event_failed(&event, error);
    }

    event_end(&event);

    return ok;
}
