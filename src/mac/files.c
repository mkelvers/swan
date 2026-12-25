#include "platform.h"
#include "text/allocate.h"

#include <copyfile.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdatomic.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <uuid/uuid.h>

static void describe(char error[ERROR_LIMIT], int code) {
    switch (code) {
    case ENOSPC:
    case EDQUOT:
        snprintf(error, ERROR_LIMIT, "The disk is full.");
        return;
    case EACCES:
    case EPERM:
        snprintf(error, ERROR_LIMIT, "You don’t have permission.");
        return;
    case EROFS:
        snprintf(error, ERROR_LIMIT, "The disk is read-only.");
        return;
    case ENOENT:
        snprintf(error, ERROR_LIMIT, "The file or its folder no longer exists.");
        return;
    default:
        snprintf(error, ERROR_LIMIT, "%s.", strerror(code));
        return;
    }
}

static FileStamp stamp_of(const struct stat *status) {
    return (FileStamp){
        .file = (int64_t)status->st_ino,
        .size = status->st_size,
        .modified = status->st_mtimespec.tv_sec * 1000000000ll + status->st_mtimespec.tv_nsec,
    };
}

FileStamp platform_stamp(const char *path) {
    struct stat status;

    return stat(path, &status) == 0 ? stamp_of(&status) : (FileStamp){0};
}

bool platform_read(const char *path, char **bytes, size_t *length, FileStamp *stamp, char error[ERROR_LIMIT]) {
    // Without this flag, opening a named pipe would wait forever.
    int file = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    struct stat status;

    if (file < 0 || fstat(file, &status) != 0) {
        describe(error, errno);

        if (file >= 0) {
            close(file);
        }

        return false;
    }

    if (!S_ISREG(status.st_mode)) {
        snprintf(error, ERROR_LIMIT, S_ISDIR(status.st_mode) ? "It’s a folder." : "It isn’t a regular file.");
        close(file);
        return false;
    }

    size_t capacity = (size_t)status.st_size + 1;
    size_t total = 0;
    char *text = allocate(capacity);

    for (;;) {
        // The file may be growing while it is read.
        if (total == capacity) {
            capacity *= 2;
            text = reallocate(text, capacity);
        }

        size_t room = capacity - total;
        ssize_t count = read(file, text + total, room < INT_MAX ? room : INT_MAX);

        if (count < 0 && errno == EINTR) {
            continue;
        }

        if (count < 0) {
            describe(error, errno);
            free(text);
            close(file);
            return false;
        }

        if (count == 0) {
            break;
        }

        total += (size_t)count;
    }

    close(file);
    *bytes = text;
    *length = total;
    *stamp = stamp_of(&status);

    return true;
}

static bool write_all(int file, const char *bytes, size_t length) {
    while (length > 0) {
        ssize_t count = write(file, bytes, length < INT_MAX ? length : INT_MAX);

        if (count < 0 && errno != EINTR) {
            return false;
        }

        if (count > 0) {
            bytes += count;
            length -= (size_t)count;
        }
    }

    return true;
}

static bool write_text(int file, const Buffer *text) {
    // Pieces can be tiny after many edits, so gather them into larger writes.
    enum { GATHER = 256 * 1024 };
    char *gathered = allocate(GATHER);
    size_t offset = 0;
    size_t length;
    bool succeeded = true;

    while (succeeded && (length = buffer_read(text, offset, GATHER, gathered)) > 0) {
        succeeded = write_all(file, gathered, length);
        offset += length;
    }

    int code = errno;
    free(gathered);
    errno = code;

    return succeeded;
}

// An ordinary fsync leaves data in the drive's own cache. Some network disks
// don't support the stronger form, so fall back to what they have.
static bool flush_to_disk(int file) {
    return fcntl(file, F_FULLFSYNC) == 0 || fsync(file) == 0;
}

static void sync_folder(const char *path) {
    char folder[PATH_MAX];
    snprintf(folder, sizeof folder, "%s", path);
    char *slash = strrchr(folder, '/');

    if (!slash) {
        return;
    }

    slash[slash == folder] = 0;
    int file = open(folder, O_RDONLY | O_CLOEXEC);

    if (file >= 0) {
        fsync(file);
        close(file);
    }
}

// Added to the name of a recovery file that is still being written. The name says
// which run it belongs to, so it can be removed once that run is gone.
#define UNFINISHED ".tmp"

bool platform_write(const char *path, WriteKind kind, const char *prefix, size_t prefix_length, const Buffer *text,
                    FileStamp *stamp, char error[ERROR_LIMIT]) {
    // Follow links, so that saving changes the file and not the link to it.
    char target[PATH_MAX];
    struct stat existing;
    bool replaces = realpath(path, target) != NULL && stat(target, &existing) == 0;

    if (!replaces) {
        snprintf(target, sizeof target, "%s", path);
    } else if (existing.st_flags & (UF_IMMUTABLE | SF_IMMUTABLE)) {
        snprintf(error, ERROR_LIMIT, "The file is locked. Unlock it in Finder first.");
        return false;
    } else if (access(target, W_OK) != 0) {
        describe(error, errno);
        return false;
    }

    // Write beside the target, then swap it in. A rename is all or nothing, so an
    // interruption at any point leaves either the old file or the new one.
    static atomic_uint counter;
    char temporary[PATH_MAX];
    const char *slash = strrchr(target, '/');
    int folder_length = slash ? (int)(slash - target) + 1 : 0;
    int file;

    // An earlier run with the same process number may have been killed and left a
    // file with this name. It can't be known to be ours, so take the next name.
    do {
        unsigned number = atomic_fetch_add(&counter, 1);
        int written = kind == WRITE_RECOVERY
                          ? snprintf(temporary, sizeof temporary, "%s" UNFINISHED, target)
                          : snprintf(temporary, sizeof temporary, "%.*s.swan-save-%d-%u", folder_length, target,
                                     getpid(), number);

        if (written >= (int)sizeof temporary) {
            snprintf(error, ERROR_LIMIT, "The path is too long.");
            return false;
        }

        file = open(temporary, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, kind == WRITE_RECOVERY ? 0600 : 0666);
    } while (file < 0 && errno == EEXIST && kind == WRITE_DOCUMENT);

    if (file < 0) {
        describe(error, errno);
        return false;
    }

    // Permissions, tags and other attributes move over to the new file. This comes
    // first because it would otherwise also bring back the old modification time.
    bool succeeded = true;

    if (replaces && kind == WRITE_DOCUMENT) {
        int source = open(target, O_RDONLY | O_CLOEXEC);

        if (source >= 0) {
            fcopyfile(source, file, NULL, COPYFILE_ACL | COPYFILE_XATTR);
            close(source);
        }

        // Only root can give a file away. For anyone else it stays their own.
        (void)fchown(file, existing.st_uid, existing.st_gid);
        succeeded = fchmod(file, existing.st_mode & 07777) == 0;
    }

    struct stat status;
    succeeded = succeeded && write_all(file, prefix, prefix_length) && write_text(file, text);
    succeeded = succeeded && (kind == WRITE_RECOVERY || flush_to_disk(file));
    succeeded = succeeded && fstat(file, &status) == 0;
    int code = errno;

    if (close(file) != 0 && succeeded) {
        succeeded = false;
        code = errno;
    }

    if (succeeded && rename(temporary, target) != 0) {
        succeeded = false;
        code = errno;
    }

    if (!succeeded) {
        unlink(temporary);
        describe(error, code);
        return false;
    }

    if (kind == WRITE_DOCUMENT) {
        sync_folder(target);
    }

    *stamp = stamp_of(&status);

    return true;
}

void platform_delete(const char *path) {
    unlink(path);
}

double platform_time(void) {
    return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9;
}

// Each run owns one recovery file and keeps a lock beside it. The system drops the
// lock however the run ends, so a file whose lock is free was left by a crash.

static const char *recovery_folder(void) {
    static char folder[PATH_MAX];
    const char *home = getenv("HOME");

    if (folder[0] || !home) {
        return folder[0] ? folder : NULL;
    }

    static const char *const parts[] = {"Library", "Application Support", "Swan", "Recovery"};
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s", home);

    for (size_t i = 0; i < sizeof parts / sizeof *parts; i++) {
        size_t length = strlen(path);
        snprintf(path + length, sizeof path - length, "/%s", parts[i]);

        if (mkdir(path, 0700) != 0 && errno != EEXIST) {
            return NULL;
        }
    }

    snprintf(folder, sizeof folder, "%s", path);

    return folder;
}

// Returns whether the lock is now ours. It is held until this process ends.
static bool take_lock(const char *lock_path) {
    int file = open(lock_path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);

    if (file < 0) {
        return false;
    }

    if (flock(file, LOCK_EX | LOCK_NB) != 0) {
        close(file);
        return false;
    }

    return true;
}

const char *platform_recovery_path(void) {
    static char path[PATH_MAX];
    const char *folder = recovery_folder();

    if (path[0] || !folder) {
        return path[0] ? path : NULL;
    }

    uuid_t id;
    uuid_string_t name;
    uuid_generate(id);
    uuid_unparse_lower(id, name);
    char lock[PATH_MAX];
    snprintf(lock, sizeof lock, "%s/%s.lock", folder, name);

    if (!take_lock(lock)) {
        return NULL;
    }

    snprintf(path, sizeof path, "%s/%s.txt", folder, name);

    return path;
}

char *platform_recovery_orphan(void) {
    const char *own = platform_recovery_path();
    const char *folder = recovery_folder();
    DIR *entries = folder ? opendir(folder) : NULL;
    char *orphan = NULL;

    if (!entries) {
        return NULL;
    }

    for (struct dirent *entry; !orphan && (entry = readdir(entries));) {
        const char *extension = strrchr(entry->d_name, '.');

        if (!extension || strcmp(extension, ".lock") != 0) {
            continue;
        }

        char lock[PATH_MAX];
        char path[PATH_MAX];
        int stem = (int)(extension - entry->d_name);
        snprintf(lock, sizeof lock, "%s/%s", folder, entry->d_name);
        snprintf(path, sizeof path, "%s/%.*s.txt", folder, stem, entry->d_name);

        if ((own && strcmp(path, own) == 0) || !take_lock(lock)) {
            continue;
        }

        char unfinished[PATH_MAX];
        snprintf(unfinished, sizeof unfinished, "%s" UNFINISHED, path);
        unlink(unfinished);

        if (access(path, F_OK) == 0) {
            orphan = strdup(path);
        } else {
            unlink(lock);
        }
    }

    closedir(entries);

    return orphan;
}
