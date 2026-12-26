#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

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
