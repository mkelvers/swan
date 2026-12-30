#include "files.h"
#include "platform/platform.h"

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <os/log.h>
#include <pthread.h>
#include <removefile.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char *in_home(const char *place) {
    const char *home = getenv("HOME");
    char path[PATH_MAX];
    int length = home ? snprintf(path, sizeof path, "%s/%s", home, place) : -1;

    return length > 0 && length < (int)sizeof path ? strdup(path) : NULL;
}

_Noreturn void platform_broken(const char *path, const char *problem) {
    fprintf(stderr, "swan: %s: %s\n", path, problem);
    // Nobody sees what an app from the Finder prints.
    os_log_fault(OS_LOG_DEFAULT, "%{public}s: %{public}s", path, problem);
    abort();
}

const char *platform_name(void) {
#ifdef __aarch64__
    return "mac-arm64";
#else
    return "mac-x64";
#endif
}

char *platform_config_folder(void) {
    return in_home(".swan");
}

char *platform_data_folder(void) {
    return in_home("Library/Application Support/Swan");
}

bool temporary_path(char path[PATH_MAX], const char *name) {
    const char *chosen = getenv("TMPDIR");
    int length = chosen && *chosen == '/' ? snprintf(path, PATH_MAX, "%s/", chosen) : -1;

    // A shell can leave one behind that is gone.
    if (length < 0 || length >= PATH_MAX || access(path, W_OK | X_OK) != 0) {
        size_t size = confstr(_CS_DARWIN_USER_TEMP_DIR, path, PATH_MAX);

        if (size == 0 || size > PATH_MAX) {
            return false;
        }
    }

    return strlcat(path, name, PATH_MAX) < PATH_MAX;
}

// The process is in the name, so that nobody has to guess whether its Swan still runs.
#define OWN_NAME "swan-editor-"

char *platform_temporary_folder(void) {
    char name[64];
    char path[PATH_MAX];
    snprintf(name, sizeof name, OWN_NAME "%d-XXXXXX", (int)getpid());

    return temporary_path(path, name) && mkdtemp(path) ? strdup(path) : NULL;
}

static bool is_leftover(const char *name) {
    if (strncmp(name, OWN_NAME, strlen(OWN_NAME)) != 0) {
        return false;
    }

    const char *process = name + strlen(OWN_NAME);
    size_t digits = strspn(process, "0123456789");
    const char *end = process + digits;

    if (digits == 0 || digits > 9 || *end != '-' || strlen(end + 1) != 6) {
        return false;
    }

    pid_t maker = (pid_t)strtol(process, NULL, 10);

    // Any other error means that there is such a process.
    return maker > 0 && kill(maker, 0) != 0 && errno == ESRCH;
}

void platform_delete_leftovers(const char *folder) {
    char place[PATH_MAX];

    if (!folder && !temporary_path(place, "")) {
        return;
    }

    folder = folder ? folder : place;
    DIR *entries = opendir(folder);

    for (struct dirent *entry; entries && (entry = readdir(entries));) {
        char path[PATH_MAX];
        struct stat status;

        if (is_leftover(entry->d_name) &&
            snprintf(path, sizeof path, "%s/%s", folder, entry->d_name) < (int)sizeof path && lstat(path, &status) == 0 &&
            status.st_uid == geteuid() && (S_ISDIR(status.st_mode) || S_ISREG(status.st_mode))) {
            platform_delete_folder(path);
        }
    }

    if (entries) {
        closedir(entries);
    }
}

const char *platform_empty_folder(void) {
    return "/var/empty";
}

bool platform_make_folder(const char *path) {
    char folder[PATH_MAX];

    if (snprintf(folder, sizeof folder, "%s", path) >= (int)sizeof folder) {
        return false;
    }

    for (char *slash = strchr(folder + 1, '/'); slash; slash = strchr(slash + 1, '/')) {
        *slash = 0;

        if (mkdir(folder, 0700) != 0 && errno != EEXIST) {
            return false;
        }

        *slash = '/';
    }

    return mkdir(folder, 0700) == 0 || errno == EEXIST;
}

void platform_delete_folder(const char *path) {
    removefile(path, NULL, REMOVEFILE_RECURSIVE);
}

bool platform_move(const char *from, const char *to) {
    return rename(from, to) == 0;
}

PlatformFunction platform_load(const char *path, const char *function, char error[ERROR_LIMIT]) {
    static pthread_mutex_t turn = PTHREAD_MUTEX_INITIALIZER;
    // The system can take 100 ms to check a new library, and the main thread would wait for all that asked before it.
    bool waits = !pthread_main_np();

    if (waits) {
        pthread_mutex_lock(&turn);
    }

    void *library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    PlatformFunction found = library ? (PlatformFunction)dlsym(library, function) : NULL;

    if (!found) {
        const char *reason = dlerror();
        snprintf(error, ERROR_LIMIT, "%s", reason ? reason : "The function is missing.");
    }

    if (waits) {
        pthread_mutex_unlock(&turn);
    }

    return found;
}
