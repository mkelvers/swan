#include "seam.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

// Only for what ends with the system call that failed, because `number` is errno.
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
    json_flag(&event.fields, "shared", stamp.shared);
    event_end(&event);

    return stamp;
}

bool seen_platform_is_missing(const char *path) {
    Event event = event_begin("file.is_missing");
    bool missing = platform_is_missing(path);
    json_text(&event.fields, "path", path);
    json_flag(&event.fields, "missing", missing);
    event_end(&event);

    return missing;
}

bool seen_platform_is_folder(const char *path) {
    Event event = event_begin("file.is_folder");
    bool folder = platform_is_folder(path);
    json_text(&event.fields, "path", path);
    json_flag(&event.fields, "folder", folder);
    event_end(&event);

    return folder;
}

bool seen_platform_is_link(const char *path) {
    Event event = event_begin("file.is_link");
    bool link = platform_is_link(path);
    json_text(&event.fields, "path", path);
    json_flag(&event.fields, "link", link);
    event_end(&event);

    return link;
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

void seen_platform_delete_leftovers(const char *folder) {
    Event event = event_begin("file.delete_leftovers");
    platform_delete_leftovers(folder);
    json_text(&event.fields, "path", folder);
    event_end(&event);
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
    json_text(&event.fields, "for", kind == WRITE_DOCUMENT ? "document" : kind == WRITE_SHARED ? "shared document" : "recovery");
    json_number(&event.fields, "bytes", (double)(prefix_length + buffer_length(text)));

    if (!ok) {
        event_failed(&event, error);
    }

    event_end(&event);

    return ok;
}

// These return nothing, so the disk says whether they worked.
static void delete_with(void (*delete)(const char *), const char *kind, const char *path, const char *function) {
    Event event = event_begin(kind);
    struct stat status;
    errno = 0;
    delete (path);
    int number = errno;
    changed();
    add_reason(&event, lstat(path, &status) != 0, number, function);
    json_text(&event.fields, "path", path);
    event_end(&event);
}

void seen_platform_delete(const char *path) {
    delete_with(platform_delete, "file.delete", path, "platform_delete");
}

void seen_platform_delete_folder(const char *path) {
    delete_with(platform_delete_folder, "file.delete_folder", path, "platform_delete_folder");
}

bool seen_platform_make_folder(const char *path) {
    Event event = event_begin("file.make_folder");
    errno = 0;
    bool ok = platform_make_folder(path);
    add_reason(&event, ok, errno, "platform_make_folder");
    changed();
    json_text(&event.fields, "path", path);
    event_end(&event);

    return ok;
}

bool seen_platform_move(const char *from, const char *to) {
    Event event = event_begin("file.move");
    errno = 0;
    bool ok = platform_move(from, to);
    add_reason(&event, ok, errno, "platform_move");
    changed();
    json_text(&event.fields, "from", from);
    json_text(&event.fields, "to", to);
    event_end(&event);

    return ok;
}

static bool one(bool (*work)(const char *, char *), const char *kind, const char *path, char *error) {
    Event event = event_begin(kind);
    bool ok = work(path, error);
    changed();
    json_text(&event.fields, "path", path);

    if (!ok) {
        event_failed(&event, error);
    }

    event_end(&event);

    return ok;
}

bool seen_platform_new_file(const char *path, char error[ERROR_LIMIT]) {
    return one(platform_new_file, "file.new", path, error);
}

bool seen_platform_new_folder(const char *path, char error[ERROR_LIMIT]) {
    return one(platform_new_folder, "file.new_folder", path, error);
}

bool seen_platform_erase(const char *path, char error[ERROR_LIMIT]) {
    return one(platform_erase, "file.erase", path, error);
}

static bool two(bool (*work)(const char *, const char *, char *), const char *kind, const char *from, const char *to,
                char *error) {
    Event event = event_begin(kind);
    bool ok = work(from, to, error);
    changed();
    json_text(&event.fields, "from", from);
    json_text(&event.fields, "to", to);

    if (!ok) {
        event_failed(&event, error);
    }

    event_end(&event);

    return ok;
}

bool seen_platform_rename(const char *from, const char *to, char error[ERROR_LIMIT]) {
    return two(platform_rename, "file.rename", from, to, error);
}

bool seen_platform_duplicate(const char *from, const char *to, char error[ERROR_LIMIT]) {
    return two(platform_duplicate, "file.duplicate", from, to, error);
}

bool seen_platform_copy_file(const char *from, const char *to) {
    Event event = event_begin("file.copy");
    bool ok = platform_copy_file(from, to);
    json_text(&event.fields, "from", from);
    json_text(&event.fields, "to", to);
    event_lost(&event, ok, "platform_copy_file");
    event_end(&event);

    return ok;
}

// The user's Trash has to stay as it is, so this one is a folder in the home of the run.
bool seen_platform_trash(const char *path, char **where, char error[ERROR_LIMIT]) {
    Event event = event_begin("file.trash");
    char place[2048];
    snprintf(place, sizeof place, "%s/Trash", getenv("HOME"));
    platform_make_folder(place);
    // The real Trash also takes two files with the same name.
    snprintf(place, sizeof place, "%s/Trash/XXXXXX", getenv("HOME"));
    size_t length = mkdtemp(place) ? strlen(place) : 0;
    snprintf(place + length, sizeof place - length, "%s", strrchr(path, '/'));
    bool ok = platform_rename(path, place, error);
    changed();
    *where = ok ? strdup(place) : NULL;
    json_text(&event.fields, "path", path);
    json_text(&event.fields, "where", *where);
    json_text(&event.fields, "stand_in", "a folder of this run");

    if (!ok) {
        event_failed(&event, error);
    }

    event_end(&event);

    return ok;
}

PlatformFunction seen_platform_load(const char *path, const char *function, char error[ERROR_LIMIT]) {
    Event event = event_begin("library.load");
    PlatformFunction loaded = platform_load(path, function, error);
    json_text(&event.fields, "path", path);
    json_text(&event.fields, "function", function);

    if (!loaded) {
        event_failed(&event, error);
    }

    event_end(&event);

    return loaded;
}
