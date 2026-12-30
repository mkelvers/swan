#include "files.h"

#include "platform/platform.h"

#include <copyfile.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <removefile.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/clonefile.h>
#include <sys/stat.h>
#include <unistd.h>

static bool failed(char error[ERROR_LIMIT]) {
    describe_error(error, errno);

    return false;
}

bool platform_new_file(const char *path, char error[ERROR_LIMIT]) {
    int file = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);

    if (file < 0) {
        return failed(error);
    }

    close(file);

    return true;
}

bool platform_new_folder(const char *path, char error[ERROR_LIMIT]) {
    return mkdir(path, 0777) == 0 || failed(error);
}

// On most disks, A and a are the same name. Two names of a file that has several aren't.
static bool changes_only_case(const char *from, const char *to) {
    struct stat old;
    struct stat new;

    return lstat(from, &old) == 0 && lstat(to, &new) == 0 && old.st_dev == new.st_dev && old.st_ino == new.st_ino &&
           (S_ISDIR(old.st_mode) || old.st_nlink == 1 || strcasecmp(from, to) == 0);
}

static bool rename_new(const char *from, const char *to) {
    if (renamex_np(from, to, RENAME_EXCL) == 0) {
        return true;
    }

    int code = errno;
    struct stat status;
    bool taken = lstat(to, &status) == 0;

    // Some disks, such as those of other computers, can't check and rename in one step.
    if ((code == EEXIST && changes_only_case(from, to)) || (code == ENOTSUP && !taken)) {
        return rename(from, to) == 0;
    }

    errno = code == ENOTSUP ? EEXIST : code;

    return false;
}

bool platform_rename(const char *from, const char *to, char error[ERROR_LIMIT]) {
    return rename_new(from, to) || failed(error);
}

bool platform_duplicate(const char *from, const char *to, char error[ERROR_LIMIT]) {
    static atomic_uint counter;
    char unfinished[PATH_MAX];
    const char *slash = strrchr(to, '/');
    int folder = slash ? (int)(slash - to) + 1 : 0;
    struct stat status;

    // An earlier run with the same process number may have left one behind.
    do {
        unsigned number = atomic_fetch_add(&counter, 1);
        int length = snprintf(unfinished, sizeof unfinished, "%.*s.swan-copy-%d-%u", folder, to, getpid(), number);

        if (length >= (int)sizeof unfinished) {
            errno = ENAMETOOLONG;
            return failed(error);
        }
    } while (lstat(unfinished, &status) == 0);

    copyfile_flags_t flags = COPYFILE_CLONE | COPYFILE_ACL | COPYFILE_RECURSIVE;

    if (copyfile(from, unfinished, NULL, flags) == 0 && rename_new(unfinished, to)) {
        return true;
    }

    int code = errno;
    removefile(unfinished, NULL, REMOVEFILE_RECURSIVE);
    describe_error(error, code);

    return false;
}

// Not with fcopyfile, which fails if it can't read who may use the file.
static bool copy_bytes(int from, int to) {
    char bytes[1 << 16];

    for (;;) {
        ssize_t count = read(from, bytes, sizeof bytes);

        if (count < 0 && errno == EINTR) {
            continue;
        }

        if (count <= 0) {
            return count == 0;
        }

        for (ssize_t done = 0; done < count;) {
            ssize_t written = write(to, bytes + done, (size_t)(count - done));

            if (written < 0 && errno != EINTR) {
                return false;
            }

            done += written > 0 ? written : 0;
        }
    }
}

static bool clone_open(int file, const char *to) {
    struct stat status;

    // A device can go on forever.
    if (fstat(file, &status) != 0 || !S_ISREG(status.st_mode)) {
        return false;
    }

    bool copied;

    if (fclonefileat(file, AT_FDCWD, to, 0) == 0) {
        // It would be locked like the file. The other flags say how to read it.
        copied = chflags(to, status.st_flags & UF_SETTABLE & ~(unsigned)(UF_IMMUTABLE | UF_APPEND)) == 0;
    } else {
        // Not every disk can make a clone.
        int copy = open(to, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        copied = copy >= 0 && copy_bytes(file, copy);
        copied = copy >= 0 && close(copy) == 0 && copied;
    }

    const struct timespec times[] = {status.st_atimespec, status.st_mtimespec};

    return copied && utimensat(AT_FDCWD, to, times, 0) == 0;
}

bool platform_clone(const char *from, const char *to) {
    // Without this flag, opening a named pipe would wait forever.
    int file = open(from, O_RDONLY | O_CLOEXEC | O_NONBLOCK);

    if (file < 0) {
        return errno == ENOENT;
    }

    bool cloned = clone_open(file, to);
    close(file);

    return cloned;
}

bool platform_erase(const char *path, char error[ERROR_LIMIT]) {
    return removefile(path, NULL, REMOVEFILE_RECURSIVE) == 0 || failed(error);
}
