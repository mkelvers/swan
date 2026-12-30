#include "platform/platform.h"

#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <os/log.h>
#include <pthread.h>
#include <removefile.h>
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

char *platform_temporary_folder(void) {
    char path[PATH_MAX];
    size_t length = confstr(_CS_DARWIN_USER_TEMP_DIR, path, sizeof path);

    if (length == 0 || length + 16 > sizeof path) {
        return NULL;
    }

    strlcat(path, "swan-XXXXXX", sizeof path);

    return mkdtemp(path) ? strdup(path) : NULL;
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
