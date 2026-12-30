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
#include <sys/proc.h>
#include <sys/stat.h>
#include <sys/time.h>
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

static bool has_open(pid_t process, const struct stat *file) {
    struct proc_fdinfo files[256];
    int bytes = proc_pidinfo(process, PROC_PIDLISTFDS, 0, files, sizeof files);
    for (int i = 0; i < bytes / (int)sizeof *files; i++) {
        struct vnode_fdinfo info;
        if (files[i].proc_fdtype == PROX_FDTYPE_VNODE &&
            proc_pidfdinfo(process, files[i].proc_fd, PROC_PIDFDVNODEINFO, &info, sizeof info) == sizeof info &&
            info.pvi.vi_stat.vst_ino == file->st_ino && info.pvi.vi_stat.vst_dev == (uint32_t)file->st_dev) {
            return true;
        }
    }
    return false;
}

static bool is_guard(pid_t process, struct proc_bsdinfo *info) {
    return proc_pidinfo(process, PROC_PIDTBSDINFO, 0, info, sizeof *info) == sizeof *info &&
           strcmp(info->pbi_comm, "guard") == 0;
}

// The processes themselves are the queue, so one that is killed leaves nothing behind. It includes the guards of older
// branches, which don't keep to it.
static bool is_next(const struct stat *lock) {
    struct proc_bsdinfo own;
    pid_t processes[4096];
    int bytes = proc_listpids(PROC_UID_ONLY, getuid(), processes, sizeof processes);
    if (bytes <= 0 || bytes == sizeof processes ||
        proc_pidinfo(getpid(), PROC_PIDTBSDINFO, 0, &own, sizeof own) != sizeof own) {
        errx(1, "cannot list all processes");
    }

    for (size_t i = 0; i < bytes / sizeof(pid_t); i++) {
        struct proc_bsdinfo other;
        struct proc_bsdinfo parent;
        // A keeper is a child of its guard.
        if (!is_guard(processes[i], &other) || other.pbi_status == SSTOP || is_guard((pid_t)other.pbi_ppid, &parent)) {
            continue;
        }

        bool earlier = other.pbi_start_tvsec != own.pbi_start_tvsec    ? other.pbi_start_tvsec < own.pbi_start_tvsec
                       : other.pbi_start_tvusec != own.pbi_start_tvusec ? other.pbi_start_tvusec < own.pbi_start_tvusec
                                                                        : other.pbi_pid < own.pbi_pid;
        pid_t child;
        // One with a child has the lock already.
        if (earlier && proc_listpids(PROC_PPID_ONLY, other.pbi_pid, &child, sizeof child) <= 0 &&
            has_open(processes[i], lock)) {
            return false;
        }
    }
    return true;
}

static void look_around(int reason) {
    (void)reason;
}

static void take_lock(pid_t parent) {
    char path[PATH_MAX];
    find_temporary(path, "swan-tests.lock");

    int file = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    struct stat lock;
    if (file < 0 || fstat(file, &lock) < 0) {
        err(1, "cannot open %s", path);
    }

    // Older guards try twice a second. The first in line gets the lock before them, because it waits in the kernel.
    sigaction(SIGALRM, &(struct sigaction){.sa_handler = look_around}, NULL);
    setitimer(ITIMER_REAL, &(struct itimerval){{0, 250000}, {0, 250000}}, NULL);

    for (bool told = false, next = false;;) {
        next = next || is_next(&lock);
        if (next && flock(file, LOCK_EX | (told ? 0 : LOCK_NB)) == 0) {
            break;
        }
        if (next && errno != EWOULDBLOCK && errno != EINTR) {
            err(1, "cannot lock %s", path);
        }
        if (getppid() != parent) {
            errx(1, "lost parent");
        }
        if (!told) {
            warnx("waiting for another Swan check to end");
            told = true;
        } else if (!next) {
            pause();
        }
    }

    setitimer(ITIMER_REAL, &(struct itimerval){0}, NULL);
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

// The one that hangs or takes too much is among these. The time is how long each has run, and the memory is in KiB.
static void list_programs(pid_t group) {
    char command[128];
    snprintf(command, sizeof command, "ps -o etime=,rss=,command= -g %d | grep '[0-9] build/' | cut -c 1-120 >&2", group);
    system(command);
}

static int watch(pid_t child, pid_t parent, size_t limit) {
    size_t most = 0;
    while (!interrupted) {
        int status;
        pid_t ended = waitpid(child, &status, WNOHANG);
        if (ended == child) {
            fprintf(stderr, "guard: used up to %zu of %zu MiB\n", most >> 20, limit >> 20);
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
        most = used > most ? used : most;
        if (used > limit) {
            warnx("check exceeded %zu MiB", limit >> 20);
            list_programs(child);
            return 1;
        }
        usleep(100000);
    }

    if (interrupted == SIGALRM) {
        warnx("check timed out");
        list_programs(child);
        return 124;
    }
    return 128 + interrupted;
}

static void cleanup(pid_t group) {
    // The command can exit while its children still own the process group.
    killpg(group, SIGTERM);
    for (int i = 0; i < 20; i++) {
        waitpid(group, NULL, WNOHANG);
        if (killpg(group, 0) < 0 && errno == ESRCH) {
            return;
        }
        usleep(50000);
    }
    killpg(group, SIGKILL);
}

// Cleans up once the guard ends, also if it was killed. The keeper has the lock too, so the next check waits for it.
static pid_t start_keeper(char *scratch, int *line) {
    int ends[2];
    if (pipe(ends) < 0 || fcntl(ends[1], F_SETFD, FD_CLOEXEC) < 0) {
        err(1, "pipe");
    }
    pid_t keeper = fork();
    if (keeper < 0) {
        err(1, "fork");
    }
    if (keeper > 0) {
        close(ends[0]);
        *line = ends[1];
        return keeper;
    }

    // What stops the guard must not stop this.
    setpgid(0, 0);
    close(ends[1]);
    pid_t group;
    bool started = read(ends[0], &group, sizeof group) == sizeof group;
    char byte;
    while (read(ends[0], &byte, 1) < 0 && errno == EINTR) {
    }
    if (started) {
        cleanup(group);
    }
    remove_scratch(scratch);
    _exit(0);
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
    int line;
    pid_t keeper = start_keeper(scratch, &line);
    signal(SIGINT, stop);
    signal(SIGTERM, stop);
    signal(SIGHUP, stop);
    signal(SIGALRM, stop);
    alarm(seconds);
    pid_t child = start(args + 3);
    signal(SIGPIPE, SIG_IGN);
    write(line, &child, sizeof child);
    int result = watch(child, parent, limit);
    close(line);

    int kept = 0;
    for (pid_t ended = 0; ended != keeper;) {
        ended = waitpid(-1, &kept, 0);
        if (ended < 0 && errno != EINTR) {
            break;
        }
    }
    // The keeper itself can be killed too.
    if (kept != 0) {
        cleanup(child);
        remove_scratch(scratch);
    }
    return result;
}
