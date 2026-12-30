#include "files.h"

#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <copyfile.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <iconv.h>
#include <limits.h>
#include <stdatomic.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

void describe_error(char error[ERROR_LIMIT], int code) {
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
    case EEXIST:
    case ENOTEMPTY:
        snprintf(error, ERROR_LIMIT, "The name is already taken.");
        return;
    case EXDEV:
        snprintf(error, ERROR_LIMIT, "It’s on another disk. Copy it instead.");
        return;
    case ENAMETOOLONG:
        snprintf(error, ERROR_LIMIT, "The name is too long.");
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
        .shared = S_ISREG(status->st_mode) && status->st_nlink > 1,
    };
}

FileStamp platform_stamp(const char *path) {
    struct stat status;

    return stat(path, &status) == 0 ? stamp_of(&status) : (FileStamp){0};
}

bool platform_is_missing(const char *path) {
    struct stat status;

    return stat(path, &status) != 0 && (errno == ENOENT || errno == ENOTDIR || errno == ELOOP);
}

char *platform_resolve(const char *path) {
    return realpath(path, NULL);
}

static bool is_ascii(const char *text) {
    while (*text && (unsigned char)*text < 0x80) {
        text++;
    }

    return !*text;
}

char *platform_compose(const char *path) {
    // Git converts paths in the same way.
    iconv_t converter = is_ascii(path) ? (iconv_t)-1 : iconv_open("UTF-8", "UTF-8-MAC");

    if (converter == (iconv_t)-1) {
        return duplicate(path);
    }

    size_t left = strlen(path);
    size_t room = 3 * left;
    char *composed = allocate(room + 1);
    char *in = (char *)path;
    char *out = composed;
    // It holds back the last letter, in case an accent follows.
    bool converted = iconv(converter, &in, &left, &out, &room) != (size_t)-1 &&
                     iconv(converter, NULL, NULL, &out, &room) != (size_t)-1;
    iconv_close(converter);

    if (!converted) {
        free(composed);
        return duplicate(path);
    }

    *out = 0;

    return composed;
}

bool platform_is_folder(const char *path) {
    struct stat status;

    return stat(path, &status) == 0 && S_ISDIR(status.st_mode);
}

bool platform_is_link(const char *path) {
    struct stat status;

    return lstat(path, &status) == 0 && S_ISLNK(status.st_mode);
}

static FolderEntry entry_of(DIR *folder, const struct dirent *found) {
    FolderEntry entry = {duplicate(found->d_name), found->d_type == DT_DIR, (int64_t)found->d_ino,
                         found->d_type == DT_LNK};
    struct stat status;

    // Asking about every file would make a large folder slow. A link that leads nowhere stays as it is.
    if ((found->d_type == DT_LNK || found->d_type == DT_UNKNOWN) &&
        fstatat(dirfd(folder), found->d_name, &status, 0) == 0) {
        entry.folder = S_ISDIR(status.st_mode);
        entry.file = (int64_t)status.st_ino;
    }

    return entry;
}

bool platform_list(const char *path, FolderEntry **entries, size_t *count, char error[ERROR_LIMIT]) {
    DIR *folder = opendir(path);
    FolderEntry *list = NULL;
    size_t length = 0;
    size_t capacity = 0;
    struct dirent *found;

    while (folder && (errno = 0, found = readdir(folder))) {
        if (strcmp(found->d_name, ".") == 0 || strcmp(found->d_name, "..") == 0) {
            continue;
        }

        if (length == capacity) {
            capacity = capacity ? 2 * capacity : 64;
            list = reallocate(list, capacity * sizeof *list);
        }

        list[length++] = entry_of(folder, found);
    }

    int code = errno;

    if (folder) {
        closedir(folder);
    }

    if (!folder || code != 0) {
        describe_error(error, code);

        for (size_t i = 0; i < length; i++) {
            free(list[i].name);
        }

        free(list);
        return false;
    }

    *entries = list;
    *count = length;

    return true;
}

bool platform_read(const char *path, char **bytes, size_t *length, FileStamp *stamp, char error[ERROR_LIMIT]) {
    // Without this flag, opening a named pipe would wait forever.
    int file = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    struct stat status;

    if (file < 0 || fstat(file, &status) != 0) {
        describe_error(error, errno);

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
            describe_error(error, errno);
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

static bool flush_to_disk(int file) {
    return fcntl(file, F_FULLFSYNC) == 0 || fsync(file) == 0;
}

static void sync_folder(const char *path, bool to_disk) {
    char folder[PATH_MAX];
    snprintf(folder, sizeof folder, "%s", path);
    char *slash = strrchr(folder, '/');

    if (!slash) {
        return;
    }

    slash[slash == folder] = 0;
    int file = open(folder, O_RDONLY | O_CLOEXEC);

    if (file >= 0) {
        (void)(to_disk ? flush_to_disk(file) : fsync(file) == 0);
        close(file);
    }
}

// Asks for no more than the write will use, because APFS would keep the rest taken.
static bool has_room(int file, const struct stat *status, off_t length) {
    off_t taken = (off_t)status->st_blocks * S_BLKSIZE;
    off_t more = length - (taken > status->st_size ? taken : status->st_size);
    fstore_t wanted = {.fst_flags = F_ALLOCATEALL, .fst_posmode = F_PEOFPOSMODE, .fst_length = more};

    return more <= 0 || fcntl(file, F_PREALLOCATE, &wanted) == 0 || (errno != ENOSPC && errno != EDQUOT);
}

static bool write_shared(const char *path, const char *prefix, size_t prefix_length, const Buffer *text,
                         FileStamp *stamp, char error[ERROR_LIMIT]) {
    off_t length = (off_t)(prefix_length + buffer_length(text));
    int file = open(path, O_WRONLY | O_CLOEXEC);
    struct stat status;

    if (file < 0 || fstat(file, &status) != 0 || !has_room(file, &status, length)) {
        describe_error(error, errno);

        if (file >= 0) {
            close(file);
        }

        return false;
    }

    // If the disk goes away while it is written, nothing can be asked about the file any more.
    *stamp = stamp_of(&status);
    bool succeeded = write_all(file, prefix, prefix_length) && write_text(file, text) &&
                     ftruncate(file, length) == 0 && flush_to_disk(file);
    int code = errno;

    if (fstat(file, &status) == 0) {
        *stamp = stamp_of(&status);
    } else if (succeeded) {
        succeeded = false;
        code = errno;
    }

    if (close(file) != 0 && succeeded) {
        succeeded = false;
        code = errno;
    }

    if (!succeeded) {
        describe_error(error, code);
    }

    return succeeded;
}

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
        describe_error(error, errno);
        return false;
    }

    if (kind == WRITE_SHARED && replaces && existing.st_nlink > 1) {
        return write_shared(target, prefix, prefix_length, text, stamp, error);
    }

    bool recovers = kind == WRITE_RECOVERY || kind == WRITE_COPY;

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
        int written = recovers
                          ? snprintf(temporary, sizeof temporary, "%s" UNFINISHED, target)
                          : snprintf(temporary, sizeof temporary, "%.*s.swan-save-%d-%u", folder_length, target,
                                     getpid(), number);

        if (written >= (int)sizeof temporary) {
            snprintf(error, ERROR_LIMIT, "The path is too long.");
            return false;
        }

        file = open(temporary, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, recovers ? 0600 : 0666);
    } while (file < 0 && errno == EEXIST && !recovers);

    if (file < 0) {
        describe_error(error, errno);
        return false;
    }

    // Permissions, tags and other attributes move over to the new file. This comes
    // first because it would otherwise also bring back the old modification time.
    bool succeeded = true;

    if (replaces && !recovers) {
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
        describe_error(error, code);
        return false;
    }

    if (kind != WRITE_RECOVERY) {
        // A disk may do these in another order, and the write that relies on a copy comes right after it.
        sync_folder(target, kind == WRITE_COPY);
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
