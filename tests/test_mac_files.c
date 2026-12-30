#include "test.h"

#include "platform/platform.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>

static char folder[PATH_MAX];

static const char *in_folder(const char *name) {
    static char paths[4][PATH_MAX];
    static int next;
    char *path = paths[next++ % 4];
    snprintf(path, PATH_MAX, "%s/%s", folder, name);

    return path;
}

static Buffer *filled(char byte, size_t length) {
    char *bytes = malloc(length + 1);
    memset(bytes, byte, length);

    return buffer_new(bytes, length);
}

static bool save(const char *path, const Buffer *text, char error[ERROR_LIMIT]) {
    FileStamp stamp;
    bool saved = platform_write(path, WRITE_DOCUMENT, "", 0, text, &stamp, error);

    if (saved) {
        FileStamp now = platform_stamp(path);
        CHECK(now.file == stamp.file && now.size == stamp.size && now.modified == stamp.modified);
    }

    return saved;
}

static bool holds(const char *path, char byte, size_t length) {
    char *bytes;
    size_t actual;
    FileStamp stamp;
    char error[ERROR_LIMIT];
    CHECK(platform_read(path, &bytes, &actual, &stamp, error));
    bool same = actual == length;

    for (size_t i = 0; same && i < length; i++) {
        same = bytes[i] == byte;
    }

    free(bytes);

    return same;
}

static void test_leftover_name(void) {
    char name[64];
    snprintf(name, sizeof name, ".swan-save-%d-0", getpid());
    const char *leftover = in_folder(name);
    int file = open(leftover, O_WRONLY | O_CREAT | O_EXCL, 0600);
    CHECK(file >= 0 && close(file) == 0);

    char error[ERROR_LIMIT];
    Buffer *text = filled('a', 100);
    const char *path = in_folder("after-leftover");
    CHECK(save(path, text, error) && holds(path, 'a', 100));
    CHECK(holds(leftover, 0, 0));
    buffer_free(text);
}

static void test_keeps_attributes(void) {
    const char *path = in_folder("script");
    char error[ERROR_LIMIT];
    Buffer *text = filled('a', 100);
    CHECK(save(path, text, error) && holds(path, 'a', 100));
    CHECK(chmod(path, 0751) == 0);
    CHECK(setxattr(path, "swan.test", "tag", 3, 0, 0) == 0);

    const char *link = in_folder("link");
    CHECK(symlink("script", link) == 0);
    Buffer *more = filled('b', 200);
    CHECK(save(link, more, error) && holds(path, 'b', 200));

    struct stat status;
    char tag[4] = {0};
    CHECK(lstat(link, &status) == 0 && S_ISLNK(status.st_mode));
    CHECK(stat(path, &status) == 0 && (status.st_mode & 07777) == 0751);
    CHECK(getxattr(path, "swan.test", tag, 3, 0, 0) == 3 && strcmp(tag, "tag") == 0);
    buffer_free(text);
    buffer_free(more);
}

static bool save_shared(const char *path, const Buffer *text, FileStamp *stamp, char error[ERROR_LIMIT]) {
    *stamp = (FileStamp){0};

    return platform_write(path, WRITE_SHARED, "", 0, text, stamp, error);
}

static void test_shared(void) {
    const char *path = in_folder("shared");
    const char *other = in_folder("shared-too");
    char error[ERROR_LIMIT];
    FileStamp stamp;
    Buffer *small = filled('s', 1000);
    Buffer *large = filled('l', 5000000);
    CHECK(save(path, small, error) && !platform_stamp(path).shared);
    CHECK(link(path, other) == 0 && chmod(path, 0751) == 0 && platform_stamp(path).shared);
    int64_t file = platform_stamp(path).file;

    // Both names get a longer text, and a shorter one.
    CHECK(save_shared(path, large, &stamp, error) && holds(path, 'l', 5000000) && holds(other, 'l', 5000000));
    CHECK(save_shared(other, small, &stamp, error) && holds(path, 's', 1000) && holds(other, 's', 1000));
    struct stat status;
    CHECK(stat(path, &status) == 0 && (status.st_mode & 0777) == 0751 && status.st_blocks < 1000);
    CHECK(platform_stamp(path).file == file && platform_stamp(path).modified == stamp.modified && stamp.shared);

    // Writing the same again takes no more of the disk.
    CHECK(save_shared(path, large, &stamp, error) && stat(path, &status) == 0);
    blkcnt_t taken = status.st_blocks;

    for (int i = 0; i < 3; i++) {
        CHECK(save_shared(path, large, &stamp, error) && stat(path, &status) == 0 && status.st_blocks == taken);
    }

    CHECK(save_shared(path, small, &stamp, error));

    // Nor does a file that grows a little each time.
    for (size_t i = 0; i < 20; i++) {
        buffer_replace(small, 0, 0, "s", 1);
        CHECK(save_shared(path, small, &stamp, error) && stat(path, &status) == 0);
    }

    CHECK(status.st_blocks * S_BLKSIZE <= 16384);

    // A write that stops in the middle says that the file has changed, and another one makes it whole.
    signal(SIGXFSZ, SIG_IGN);
    struct rlimit before;
    getrlimit(RLIMIT_FSIZE, &before);
    CHECK(setrlimit(RLIMIT_FSIZE, &(struct rlimit){20000, before.rlim_max}) == 0);
    CHECK(!save_shared(path, large, &stamp, error) && error[0]);
    CHECK(setrlimit(RLIMIT_FSIZE, &before) == 0);
    CHECK(stamp.modified == platform_stamp(path).modified && !holds(path, 's', 1000));
    CHECK(save_shared(path, large, &stamp, error) && holds(other, 'l', 5000000));
    CHECK(stat(path, &status) == 0 && status.st_blocks <= taken);

    // A file with one name is replaced, as ever.
    CHECK(unlink(other) == 0 && save_shared(path, small, &stamp, error) && holds(path, 's', 1020));
    CHECK(platform_stamp(path).file != file);
    buffer_free(small);
    buffer_free(large);
}

static void test_refuses(void) {
    char error[ERROR_LIMIT];
    Buffer *text = filled('n', 50000);

    const char *read_only = in_folder("read-only");
    CHECK(save(read_only, text, error) && chmod(read_only, 0444) == 0);
    CHECK(!save(read_only, text, error) && strstr(error, "permission"));

    const char *locked = in_folder("locked");
    CHECK(save(locked, text, error) && chflags(locked, UF_IMMUTABLE) == 0);
    CHECK(!save(locked, text, error) && strstr(error, "locked"));
    CHECK(chflags(locked, 0) == 0);

    CHECK(!save(in_folder("missing/file"), text, error) && strstr(error, "folder"));

    char *bytes;
    size_t length;
    FileStamp stamp;
    CHECK(!platform_read(folder, &bytes, &length, &stamp, error) && strstr(error, "folder"));
    CHECK(!platform_read(in_folder("nothing"), &bytes, &length, &stamp, error));
    CHECK(platform_is_folder(folder) && !platform_is_folder(read_only) && !platform_is_folder(in_folder("nothing")));

    const char *link = in_folder("lost link");
    CHECK(symlink("nothing", link) == 0 && platform_is_link(link) && !platform_is_link(folder));
    CHECK(!platform_is_link(in_folder("nothing")));

    // Hitting a size limit halfway stands in for a disk that fills up.
    const char *full = in_folder("full");
    Buffer *old = filled('o', 1000);
    CHECK(save(full, old, error));
    signal(SIGXFSZ, SIG_IGN);
    struct rlimit before;
    getrlimit(RLIMIT_FSIZE, &before);
    struct rlimit small = {20000, before.rlim_max};
    CHECK(setrlimit(RLIMIT_FSIZE, &small) == 0);
    CHECK(!save(full, text, error));
    CHECK(setrlimit(RLIMIT_FSIZE, &before) == 0);
    CHECK(holds(full, 'o', 1000));
    buffer_free(text);
    buffer_free(old);
}

static void test_killed_while_saving(uint64_t seed) {
    enum { FIRST = 3000000, SECOND = 2000000, ROUNDS = 60 };
    const char *path = in_folder("killed");
    char error[ERROR_LIMIT];
    Buffer *first = filled('1', FIRST);
    Buffer *second = filled('2', SECOND);
    CHECK(save(path, first, error));
    uint64_t random = seed + 11;
    int seen[2] = {0};

    pid_t parent = getpid();

    for (int round = 0; round < ROUNDS; round++) {
        pid_t child = fork();
        CHECK(child >= 0);

        if (child == 0) {
            // It would write to the disk for hours if the test itself is killed.
            while (getppid() == parent) {
                save(path, second, error);
                save(path, first, error);
            }

            _exit(0);
        }

        usleep(random_number(&random) % 30000);
        kill(child, SIGKILL);
        CHECK(waitpid(child, NULL, 0) == child);
        bool is_first = holds(path, '1', FIRST);
        CHECK(is_first || holds(path, '2', SECOND));
        seen[!is_first]++;
    }

    printf("mac files: survived %d kills (%d and %d of each version)\n", ROUNDS, seen[0], seen[1]);
    buffer_free(first);
    buffer_free(second);
}

static void test_recovery(void) {
    int ready[2];
    CHECK(pipe(ready) == 0);
    pid_t parent = getpid();
    pid_t child = fork();

    if (child == 0) {
        Buffer *text = filled('r', 10);
        FileStamp stamp;
        char error[ERROR_LIMIT];
        CHECK(platform_write(platform_recovery_new(), WRITE_RECOVERY, "", 0, text, &stamp, error));
        CHECK(write(ready[1], "!", 1) == 1);

        while (getppid() == parent) {
            usleep(100000);
        }

        _exit(0);
    }

    char byte;
    CHECK(read(ready[0], &byte, 1) == 1);

    // While that run lives, its work is its own.
    CHECK(!platform_recovery_orphan());
    kill(child, SIGKILL);
    waitpid(child, NULL, 0);
    char *orphan = platform_recovery_orphan();
    CHECK(orphan && holds(orphan, 'r', 10));
    struct stat status;
    CHECK(stat(orphan, &status) == 0 && (status.st_mode & 0777) == 0600);
    platform_delete(orphan);
    free(orphan);
}

static void test_killed_while_recovering(void) {
    pid_t child = fork();
    CHECK(child >= 0);

    if (child == 0) {
        Buffer *old = filled('o', 1000);
        Buffer *text = filled('n', 50000);
        FileStamp stamp;
        char error[ERROR_LIMIT];
        const char *path = platform_recovery_new();
        CHECK(platform_write(path, WRITE_RECOVERY, "", 0, old, &stamp, error));

        // Going over the size limit ends the process in the middle of the write.
        signal(SIGXFSZ, SIG_DFL);
        CHECK(setrlimit(RLIMIT_FSIZE, &(struct rlimit){20000, 20000}) == 0);
        platform_write(path, WRITE_RECOVERY, "", 0, text, &stamp, error);
        _exit(0);
    }

    int result;
    CHECK(waitpid(child, &result, 0) == child && WIFSIGNALED(result) && WTERMSIG(result) == SIGXFSZ);

    const char *recovery = in_folder("Library/Application Support/Swan/Recovery");
    const char *unrelated = in_folder("Library/Application Support/Swan/Recovery/notes.txt.tmp");
    int file = open(unrelated, O_WRONLY | O_CREAT | O_EXCL, 0600);
    CHECK(file >= 0 && close(file) == 0);

    char *orphan = platform_recovery_orphan();
    CHECK(orphan && holds(orphan, 'o', 1000));
    free(orphan);

    DIR *entries = opendir(recovery);
    CHECK(entries);
    int others = 0;

    for (struct dirent *entry; (entry = readdir(entries));) {
        const char *extension = strrchr(entry->d_name, '.');
        bool expected = entry->d_type == DT_DIR || strcmp(extension, ".txt") == 0 || strcmp(extension, ".lock") == 0;
        others += !expected;
    }

    closedir(entries);
    CHECK(others == 1 && access(unrelated, F_OK) == 0);
}

static void test_folders(void) {
    char *data = platform_data_folder();
    CHECK(strcmp(data, in_folder("Library/Application Support/Swan")) == 0);
    free(data);
    char *config = platform_config_folder();
    CHECK(strcmp(config, in_folder(".swan")) == 0);
    free(config);

    char *temporary = platform_temporary_folder();
    char *other = platform_temporary_folder();
    CHECK(temporary && other && strcmp(temporary, other) != 0);
    char inside[PATH_MAX];
    snprintf(inside, sizeof inside, "%s/a/b", temporary);
    CHECK(platform_make_folder(inside) && platform_make_folder(inside));
    CHECK(platform_move(temporary, in_folder("moved")) && access(temporary, F_OK) != 0);
    CHECK(access(in_folder("moved/a/b"), F_OK) == 0);
    platform_delete_folder(in_folder("moved"));
    platform_delete_folder(other);
    CHECK(access(in_folder("moved"), F_OK) != 0 && access(other, F_OK) != 0);
    free(temporary);
    free(other);
    CHECK(save(in_folder("file"), filled('a', 1), (char[ERROR_LIMIT]){0}));
    CHECK(!platform_make_folder(in_folder("file/a")));

    CHECK(platform_run((const char *const[]){"true", NULL}) && !platform_run((const char *const[]){"false", NULL}));
    CHECK(!platform_run((const char *const[]){"no-such-program", NULL}));
    CHECK(unsetenv("HOME") == 0 && !platform_config_folder() && !platform_data_folder());
}

static bool is_there(const char *path) {
    struct stat status;

    return lstat(path, &status) == 0;
}

static void test_leftovers(void) {
    char place[PATH_MAX];
    snprintf(place, sizeof place, "%s", in_folder("temporary"));
    CHECK(platform_make_folder(place) && setenv("TMPDIR", place, 1) == 0);
    int ready[2];
    int done[2];
    CHECK(pipe(ready) == 0 && pipe(done) == 0);
    char running[PATH_MAX] = {0};
    char killed[PATH_MAX] = {0};
    pid_t other = fork();
    CHECK(other >= 0);

    if (other == 0) {
        char *made = platform_temporary_folder();
        CHECK(made && write(ready[1], made, strlen(made) + 1) > 0);
        pause();
    }

    CHECK(read(ready[0], running, sizeof running) > 0 && strncmp(running, place, strlen(place)) == 0);
    pid_t gone = fork();
    CHECK(gone >= 0);

    if (gone == 0) {
        char *made = platform_temporary_folder();
        char inside[PATH_MAX];
        snprintf(inside, sizeof inside, "%s/deep/er", made);
        CHECK(platform_make_folder(inside) && write(ready[1], made, strlen(made) + 1) > 0);
        raise(SIGKILL);
    }

    CHECK(read(ready[0], killed, sizeof killed) > 0 && waitpid(gone, NULL, 0) == gone && is_there(killed));
    char *own = platform_temporary_folder();

    // No process has a number this high.
    static const char *const kept[] = {
        "temporary/swan-abcdef",           "temporary/swan-editor-999999-abcde",  "temporary/swan-editor-999999-abcdefg",
        "temporary/swan-editor--1-abcdef", "temporary/swan-editor-0-abcdef",      "temporary/swan-editor-abcdef",
        "temporary/other-999999-abcdef",   "temporary/my-swan-editor-999999-abcdef",
    };

    for (size_t i = 0; i < sizeof kept / sizeof *kept; i++) {
        CHECK(platform_make_folder(in_folder(kept[i])));
    }

    char target[PATH_MAX];
    snprintf(target, sizeof target, "%s", in_folder("temporary/precious"));
    CHECK(platform_make_folder(target) && symlink(target, in_folder("temporary/swan-editor-999999-linked")) == 0);
    CHECK(save(in_folder("temporary/swan-editor-999999-ABC123"), filled('a', 1), (char[ERROR_LIMIT]){0}));
    platform_delete_leftovers(NULL);
    CHECK(!is_there(killed) && is_there(running) && is_there(own) && is_there(target));
    CHECK(!is_there(in_folder("temporary/swan-editor-999999-ABC123")));
    CHECK(is_there(in_folder("temporary/swan-editor-999999-linked")));

    for (size_t i = 0; i < sizeof kept / sizeof *kept; i++) {
        CHECK(is_there(in_folder(kept[i])));
    }

    CHECK(kill(other, SIGKILL) == 0 && waitpid(other, NULL, 0) == other);
    platform_delete_leftovers(place);
    CHECK(!is_there(running) && is_there(own));
    platform_delete_leftovers(in_folder("nowhere"));
    free(own);

    CHECK(setenv("TMPDIR", in_folder("nowhere"), 1) == 0);
    char *fallback = platform_temporary_folder();
    CHECK(fallback && is_there(fallback));
    platform_delete_folder(fallback);
    free(fallback);
}

static const FolderEntry *entry_named(const FolderEntry *entries, size_t count, const char *name) {
    for (size_t i = 0; i < count; i++) {
        if (strcmp(entries[i].name, name) == 0) {
            return &entries[i];
        }
    }

    return NULL;
}

static void test_listing(void) {
    char error[ERROR_LIMIT];
    CHECK(platform_make_folder(in_folder("list/folder")) && platform_make_folder(in_folder("list/closed")));
    CHECK(save(in_folder("list/file ærø 漢字"), filled('a', 3), error));
    CHECK(symlink("..", in_folder("list/back")) == 0 && symlink("nowhere", in_folder("list/broken")) == 0);
    CHECK(symlink("file ærø 漢字", in_folder("list/link")) == 0);

    FolderEntry *entries;
    size_t count;
    CHECK(platform_list(in_folder("list"), &entries, &count, error) && count == 6);
    const FolderEntry *file = entry_named(entries, count, "file ærø 漢字");
    CHECK(file && !file->folder && file->file == platform_stamp(in_folder("list/file ærø 漢字")).file);
    CHECK(entry_named(entries, count, "folder")->folder && entry_named(entries, count, "back")->folder);
    CHECK(!entry_named(entries, count, "broken")->folder && !entry_named(entries, count, "link")->folder);
    CHECK(entry_named(entries, count, "link")->file == file->file);
    CHECK(entry_named(entries, count, "link")->link && entry_named(entries, count, "back")->link && !file->link);

    for (size_t i = 0; i < count; i++) {
        free(entries[i].name);
    }

    free(entries);
    char *direct = platform_resolve(in_folder("list/folder"));
    char *linked = platform_resolve(in_folder("list/back/list/folder"));
    CHECK(direct && linked && strcmp(direct, linked) == 0);
    free(direct);
    free(linked);
    CHECK(!platform_resolve(in_folder("list/broken")));
    CHECK(platform_list(in_folder("list/back/list/folder"), &entries, &count, error) && count == 0);
    free(entries);

    CHECK(chmod(in_folder("list/closed"), 0) == 0);
    CHECK(!platform_list(in_folder("list/closed"), &entries, &count, error) && strstr(error, "permission"));
    CHECK(chmod(in_folder("list/closed"), 0700) == 0);
    CHECK(!platform_list(in_folder("list/none"), &entries, &count, error) && strstr(error, "no longer exists"));
    CHECK(!platform_list(in_folder("list/link"), &entries, &count, error));
}

static void test_changing(void) {
    char error[ERROR_LIMIT];
    CHECK(platform_new_folder(in_folder("change"), error) && !platform_new_folder(in_folder("change"), error));
    CHECK(strstr(error, "already taken"));
    char from[PATH_MAX];
    snprintf(from, sizeof from, "%s", in_folder("change/a.txt"));
    CHECK(platform_new_file(from, error) && !platform_new_file(from, error) && strstr(error, "already taken"));
    CHECK(!platform_new_file(in_folder("none/a.txt"), error) && strstr(error, "no longer exists"));

    // Nothing is ever replaced, but the case of a name can change.
    CHECK(save(from, filled('a', 5), error) && save(in_folder("change/b.txt"), filled('b', 7), error));
    CHECK(!platform_rename(from, in_folder("change/b.txt"), error) && strstr(error, "already taken"));
    CHECK(platform_stamp(from).size == 5 && platform_stamp(in_folder("change/b.txt")).size == 7);
    CHECK(platform_rename(from, in_folder("change/A.txt"), error));
    CHECK(platform_rename(in_folder("change/b.txt"), in_folder("change/c.txt"), error));
    CHECK(!platform_rename(in_folder("change/b.txt"), in_folder("change/d.txt"), error));
    snprintf(from, sizeof from, "%s", in_folder("change/c.txt"));
    CHECK(link(from, in_folder("change/e.txt")) == 0);
    CHECK(!platform_rename(from, in_folder("change/e.txt"), error) && strstr(error, "already taken"));

    // A copy has everything that is in a folder, and links stay links.
    char inner[PATH_MAX];
    snprintf(inner, sizeof inner, "%s", in_folder("change/in"));
    CHECK(platform_new_folder(inner, error) && platform_rename(from, in_folder("change/in/c.txt"), error));
    CHECK(symlink("c.txt", in_folder("change/in/link")) == 0 && symlink("none", in_folder("change/in/broken")) == 0);
    CHECK(!platform_rename(inner, in_folder("change/in/deeper"), error));
    CHECK(platform_duplicate(inner, in_folder("change/copy"), error));
    CHECK(platform_stamp(in_folder("change/copy/c.txt")).size == 7);
    char target[PATH_MAX] = {0};
    CHECK(readlink(in_folder("change/copy/broken"), target, sizeof target - 1) == 4 && strcmp(target, "none") == 0);
    CHECK(!platform_duplicate(inner, in_folder("change/copy"), error) && strstr(error, "already taken"));
    CHECK(access(in_folder("change/copy/in"), F_OK) != 0);

    // One that fails halfway leaves nothing.
    FolderEntry *entries;
    size_t before;
    size_t after;
    CHECK(save(in_folder("change/in/secret"), filled('s', 3), error) && chmod(in_folder("change/in/secret"), 0) == 0);
    CHECK(platform_list(in_folder("change"), &entries, &before, error));
    CHECK(!platform_duplicate(inner, in_folder("change/other"), error) && strstr(error, "permission"));
    CHECK(platform_list(in_folder("change"), &entries, &after, error) && after == before);

    // A folder goes with everything in it, but not what a link leads to.
    CHECK(save(in_folder("change/kept.txt"), filled('k', 3), error));
    CHECK(symlink("../kept.txt", in_folder("change/in/out")) == 0);
    CHECK(platform_erase(inner, error) && access(inner, F_OK) != 0);
    CHECK(platform_stamp(in_folder("change/kept.txt")).size == 3);
    CHECK(!platform_erase(inner, error) && strstr(error, "no longer exists"));

    // One that may not be deleted says so.
    CHECK(platform_new_folder(inner, error) && platform_new_file(in_folder("change/in/a.txt"), error));
    CHECK(chmod(inner, 0500) == 0 && !platform_erase(inner, error) && strstr(error, "permission"));
    CHECK(chmod(inner, 0700) == 0 && platform_erase(inner, error));
}

static void test_filter(void) {
    // Far more than a pipe holds.
    size_t length = 5000000;
    char *input = malloc(length);
    memset(input, 'x', length);
    char *output;
    size_t output_length;
    CHECK(platform_filter((const char *const[]){"cat", NULL}, input, length, &output, &output_length) == 0);
    CHECK(output_length == length && memcmp(input, output, length) == 0);
    free(output);

    // A program that doesn't read its input.
    const char *const says[] = {"sh", "-c", "printf 'a\\0b'; exit 3", NULL};
    CHECK(platform_filter(says, input, length, &output, &output_length) == 3);
    CHECK(output_length == 3 && memcmp(output, "a\0b", 3) == 0);
    free(output);
    free(input);

    CHECK(platform_filter((const char *const[]){"no-such-program", NULL}, "", 0, &output, &output_length) == -1);
    CHECK(!output && output_length == 0);
    const char *const dies[] = {"sh", "-c", "kill -9 $$", NULL};
    CHECK(platform_filter(dies, "", 0, &output, &output_length) == -1);
    free(output);
}

static void in_own_process(void (*test)(void)) {
    pid_t child = fork();
    CHECK(child >= 0);

    if (child == 0) {
        test();
        _exit(0);
    }

    int result;
    CHECK(waitpid(child, &result, 0) == child && WIFEXITED(result) && WEXITSTATUS(result) == 0);
}

static void *filter_often(void *unused) {
    for (int i = 0; i < 60; i++) {
        char *output;
        size_t length;
        CHECK(platform_filter((const char *const[]){"true", NULL}, "", 0, &output, &length) == 0);
        free(output);
    }

    return NULL;
}

// Several can run at once, and Swan still has to stop when it is told to.
static void test_filters_at_once(void) {
    pthread_t threads[4];
    sigset_t blocked;

    for (int i = 0; i < 4; i++) {
        CHECK(pthread_create(&threads[i], NULL, filter_often, NULL) == 0);
    }

    for (int i = 0; i < 4; i++) {
        CHECK(pthread_join(threads[i], NULL) == 0);
    }

    CHECK(sigprocmask(SIG_BLOCK, NULL, &blocked) == 0 && !sigismember(&blocked, SIGTERM));
}

int main(int count, char **arguments) {
    CHECK(count > 1);
    snprintf(folder, sizeof folder, "%s", arguments[1]);
    test_leftover_name(); // First, while the names still start from zero.
    test_keeps_attributes();
    test_shared();
    test_refuses();
    test_listing();
    test_changing();
    test_filter();
    test_filters_at_once();
    test_killed_while_saving((uint64_t)getpid());
    CHECK(setenv("HOME", folder, 1) == 0);
    in_own_process(test_recovery);
    in_own_process(test_killed_while_recovering);
    in_own_process(test_folders);
    in_own_process(test_leftovers);
    printf("mac files: passed\n");
}
