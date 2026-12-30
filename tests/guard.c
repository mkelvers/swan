#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <fts.h>
#include <libproc.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static volatile sig_atomic_t interrupted;

static void stop(int reason) {
    interrupted = reason;
}

static void find_temporary(char path[PATH_MAX], const char *name) {
    size_t size = confstr(_CS_DARWIN_USER_TEMP_DIR, path, PATH_MAX);
    if (!size || size > PATH_MAX || strlcat(path, name, PATH_MAX) >= PATH_MAX) {
        errx(1, "cannot locate the per-user temporary folder");
    }
}

static void take_lock(pid_t parent) {
    char path[PATH_MAX];
    find_temporary(path, "swan-tests.lock");

    int file = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (file < 0) {
        err(1, "cannot open %s", path);
    }

    for (bool told = false; flock(file, LOCK_EX | LOCK_NB) < 0;) {
        if (errno != EWOULDBLOCK) {
            err(1, "cannot lock %s", path);
        }
        if (getppid() != parent) {
            errx(1, "lost parent");
        }
        if (!told) {
            warnx("waiting for another Swan check to end");
            told = true;
        }
        usleep(500000);
    }
}

static void remove_scratch(char *path) {
    FTS *folder = fts_open((char *[]){path, NULL}, FTS_PHYSICAL, NULL);
    if (!folder) {
        err(1, "cannot look in %s", path);
    }

    // Go makes the folders of its modules read-only, and a stopped test can leave locked files.
    for (FTSENT *entry; (entry = fts_read(folder));) {
        if (entry->fts_info == FTS_D) {
            lchflags(entry->fts_accpath, 0);
            chmod(entry->fts_accpath, 0700);
        } else if (remove(entry->fts_accpath) < 0 && errno == EPERM) {
            lchflags(entry->fts_accpath, 0);
            remove(entry->fts_accpath);
        }
    }

    fts_close(folder);
    if (access(path, F_OK) == 0) {
        warnx("cannot remove all of %s", path);
    }
}

// Only the check that holds the lock uses the folder, so what is in it is from one that was killed.
static void make_scratch(char path[PATH_MAX]) {
    find_temporary(path, "swan-check-scratch");
    remove_scratch(path);
    // What can't be removed must not stop every check after it.
    if ((mkdir(path, 0700) < 0 && errno != EEXIST) || setenv("TMPDIR", path, 1) < 0) {
        err(1, "cannot make %s", path);
    }
}

static void check_running(void) {
    pid_t processes[4096];
    int bytes = proc_listpids(PROC_ALL_PIDS, 0, processes, sizeof processes);
    if (bytes <= 0 || bytes == sizeof processes) {
        errx(1, "cannot list all processes");
    }

    for (size_t i = 0; i < bytes / sizeof(pid_t); i++) {
        char path[PROC_PIDPATHINFO_MAXSIZE];
        if (proc_pidpath(processes[i], path, sizeof path) <= 0) {
            continue;
        }

        const char *name = strrchr(path, '/');
        if (name && (strcmp(name, "/Swan") == 0 || strcmp(name, "/swan") == 0 ||
                     (strcmp(name, "/app") == 0 && strstr(path, "/swan/") && strstr(path, "/build/app")))) {
            errx(1, "close %s (pid %d) before running checks", path, processes[i]);
        }
    }
}

static size_t memory_used(pid_t group) {
    pid_t processes[512];
    int bytes = proc_listpids(PROC_PGRP_ONLY, group, processes, sizeof processes);
    if (bytes < 0 || bytes == sizeof processes) {
        return SIZE_MAX;
    }

    size_t total = 0;
    for (size_t i = 0; i < bytes / sizeof(pid_t); i++) {
        struct rusage_info_v4 usage;
        if (proc_pid_rusage(processes[i], RUSAGE_INFO_V4, (rusage_info_t *)&usage) == 0) {
            total += usage.ri_phys_footprint;
        }
    }
    return total;
}

static pid_t start(char **command) {
    posix_spawnattr_t attributes;
    int error = posix_spawnattr_init(&attributes);
    if (!error) {
        error = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    }
    if (!error) {
        error = posix_spawnattr_setpgroup(&attributes, 0);
    }
    pid_t child;
    if (!error) {
        error = posix_spawnp(&child, command[0], NULL, &attributes, command, environ);
    }
    if (error) {
        errx(1, "%s: %s", command[0], strerror(error));
    }
    posix_spawnattr_destroy(&attributes);
    return child;
}

static int watch(pid_t child, pid_t parent, size_t limit) {
    while (!interrupted) {
        int status;
        pid_t ended = waitpid(child, &status, WNOHANG);
        if (ended == child) {
            return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        }
        if (ended < 0 && errno != EINTR) {
            warn("waitpid");
            return 1;
        }
        if (getppid() != parent) {
            warnx("lost parent");
            return 1;
        }
        size_t used = memory_used(child);
        if (used == SIZE_MAX) {
            warnx("cannot monitor process group");
            return 1;
        }
        if (used > limit) {
            warnx("check exceeded %zu MiB", limit >> 20);
            return 1;
        }
        usleep(100000);
    }

    if (interrupted == SIGALRM) {
        warnx("check timed out");
        return 124;
    }
    return 128 + interrupted;
}

static void cleanup(pid_t child) {
    // The command can exit while its children still own the process group.
    killpg(child, SIGTERM);
    for (int i = 0; i < 20; i++) {
        waitpid(child, NULL, WNOHANG);
        if (killpg(child, 0) < 0 && errno == ESRCH) {
            return;
        }
        usleep(50000);
    }
    killpg(child, SIGKILL);
    while (waitpid(child, NULL, 0) < 0 && errno == EINTR) {
    }
}

static unsigned number(const char *text) {
    char *end;
    long value = strtol(text, &end, 10);
    if (*end || value < 1 || value > 65536) {
        errx(1, "invalid limit: %s", text);
    }
    return (unsigned)value;
}

int main(int count, char **args) {
    if (count < 4) {
        errx(1, "usage: guard seconds megabytes command [arguments...]");
    }
    unsigned seconds = number(args[1]);
    size_t limit = (size_t)number(args[2]) << 20;
    pid_t parent = getppid();
    take_lock(parent);
    check_running();
    char scratch[PATH_MAX];
    make_scratch(scratch);
    signal(SIGINT, stop);
    signal(SIGTERM, stop);
    signal(SIGHUP, stop);
    signal(SIGALRM, stop);
    alarm(seconds);
    pid_t child = start(args + 3);
    int result = watch(child, parent, limit);
    cleanup(child);
    remove_scratch(scratch);
    return result;
}
