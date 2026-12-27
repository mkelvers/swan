#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <paths.h>
#include <spawn.h>
#include <string.h>
#include <sys/stat.h>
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

static bool can_run(const char *path) {
    struct stat status;

    return stat(path, &status) == 0 && S_ISREG(status.st_mode) && access(path, X_OK) == 0;
}

// Of Xcode or the Command Line Tools, or NULL without either.
static char *developer_folder(void) {
    char *output;
    size_t length;
    int result = platform_filter((const char *const[]){"/usr/bin/xcode-select", "-p", NULL}, "", 0, &output, &length);

    if (result != 0) {
        free(output);
        return NULL;
    }

    output[strcspn(output, "\n")] = 0;

    return output;
}

// Without them, the git that comes with macOS only asks to install them, each time it runs.
static bool has_developer_tools(void) {
    char *folder = developer_folder();
    bool found = folder;
    free(folder);

    return found;
}

int platform_frameworks(char *folders[FRAMEWORK_FOLDERS]) {
    // The first two are in Xcode, and the last is in the Command Line Tools.
    static const char *const places[] = {
        "Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk",
        "Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS.sdk",
        "SDKs/MacOSX.sdk",
    };
    char *developer = developer_folder();
    int count = 0;

    for (size_t i = 0; developer && i < sizeof places / sizeof *places; i++) {
        char path[PATH_MAX];
        int length = snprintf(path, sizeof path, "%s/%s/System/Library/Frameworks", developer, places[i]);

        if (length < (int)sizeof path) {
            folders[count++] = duplicate(path);
        }
    }

    free(developer);

    return count;
}

bool platform_has_program(const char *name) {
    if (strchr(name, '/')) {
        return can_run(name);
    }

    const char *folders = getenv("PATH");
    char *copy = duplicate(folders ? folders : _PATH_DEFPATH);
    char *rest = copy;
    bool found = false;

    for (char *folder; !found && (folder = strsep(&rest, ":"));) {
        char path[PATH_MAX];
        int length = snprintf(path, sizeof path, "%s/%s", *folder ? folder : ".", name);
        found = length < (int)sizeof path && can_run(path) &&
                (strcmp(path, "/usr/bin/git") != 0 || has_developer_tools());
    }

    free(copy);

    return found;
}

static int run(const char *const *arguments, const posix_spawn_file_actions_t *actions) {
    char **environment = environment_without_git();
    pid_t child;
    int result = posix_spawnp(&child, arguments[0], actions, NULL, (char *const *)arguments, environment);
    free(environment);

    if (result != 0) {
        return -1;
    }

    pid_t waited;

    do {
        waited = waitpid(child, &result, 0);
    } while (waited < 0 && errno == EINTR);

    return waited == child && WIFEXITED(result) ? WEXITSTATUS(result) : -1;
}

bool platform_run(const char *const *arguments) {
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    int result = run(arguments, &actions);
    posix_spawn_file_actions_destroy(&actions);

    return result == 0;
}

static char *read_all(FILE *file, size_t *length) {
    struct stat status;

    if (fstat(fileno(file), &status) != 0) {
        return NULL;
    }

    *length = (size_t)status.st_size;
    char *bytes = allocate(*length + 1);
    bytes[*length] = 0;
    rewind(file);

    if (fread(bytes, 1, *length, file) != *length) {
        free(bytes);
        return NULL;
    }

    return bytes;
}

// Pipes would have to be written and read at the same time, which files don't need.
int platform_filter(const char *const *arguments, const char *input, size_t length, char **output,
                    size_t *output_length) {
    FILE *given = tmpfile();
    FILE *answered = tmpfile();
    int result = -1;
    *output = NULL;
    *output_length = 0;

    if (given && answered && fwrite(input, 1, length, given) == length && fseek(given, 0, SEEK_SET) == 0) {
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_adddup2(&actions, fileno(given), STDIN_FILENO);
        posix_spawn_file_actions_adddup2(&actions, fileno(answered), STDOUT_FILENO);
        posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
        result = run(arguments, &actions);
        posix_spawn_file_actions_destroy(&actions);
    }

    if (result >= 0 && !(*output = read_all(answered, output_length))) {
        *output_length = 0;
        result = -1;
    }

    if (given) {
        fclose(given);
    }

    if (answered) {
        fclose(answered);
    }

    return result;
}
