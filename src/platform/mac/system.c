#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <removefile.h>
#include <spawn.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static char *in_home(const char *place) {
    const char *home = getenv("HOME");
    char path[PATH_MAX];
    int length = home ? snprintf(path, sizeof path, "%s/%s", home, place) : -1;

    return length > 0 && length < (int)sizeof path ? strdup(path) : NULL;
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

// Git sets variables such as GIT_DIR for the editor it opens. They would point other git commands at that
// project. It must not ask for a password either, because nobody would see the question.
static char **environment_without_git(void) {
    size_t count = 0;

    while (environ[count]) {
        count++;
    }

    char **kept = allocate((count + 2) * sizeof *kept);
    size_t length = 0;

    for (size_t i = 0; i < count; i++) {
        if (strncmp(environ[i], "GIT_", 4) != 0) {
            kept[length++] = environ[i];
        }
    }

    kept[length++] = "GIT_TERMINAL_PROMPT=0";
    kept[length] = NULL;

    return kept;
}

bool platform_run(const char *const *arguments) {
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    char **environment = environment_without_git();
    pid_t child;
    int result = posix_spawnp(&child, arguments[0], &actions, NULL, (char *const *)arguments, environment);
    posix_spawn_file_actions_destroy(&actions);
    free(environment);

    if (result != 0) {
        return false;
    }

    pid_t waited;

    do {
        waited = waitpid(child, &result, 0);
    } while (waited < 0 && errno == EINTR);

    return waited == child && WIFEXITED(result) && WEXITSTATUS(result) == 0;
}

PlatformFunction platform_load(const char *path, const char *function, char error[ERROR_LIMIT]) {
    void *library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    PlatformFunction found = library ? (PlatformFunction)dlsym(library, function) : NULL;

    if (!found) {
        const char *reason = dlerror();
        snprintf(error, ERROR_LIMIT, "%s", reason ? reason : "The function is missing.");
    }

    return found;
}
