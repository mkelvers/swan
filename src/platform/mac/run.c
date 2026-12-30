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
static char **environment_without_git(const char *const *added, size_t added_count) {
    size_t count = 0;

    while (environ[count]) {
        count++;
    }

    char **kept = allocate((count + added_count + 3) * sizeof *kept);
    size_t length = 0;

    for (size_t i = 0; i < count; i++) {
        if (strncmp(environ[i], "GIT_", 4) != 0) {
            kept[length++] = environ[i];
        }
    }

    kept[length++] = "GIT_TERMINAL_PROMPT=0";
    // Git would fetch objects that are missing, with a program that the repository can choose.
    kept[length++] = "GIT_NO_LAZY_FETCH=1";

    for (size_t i = 0; i < added_count; i++) {
        kept[length++] = (char *)added[i];
    }

    kept[length] = NULL;

    return kept;
}

static bool can_run(const char *path) {
    struct stat status;

    return stat(path, &status) == 0 && S_ISREG(status.st_mode) && access(path, X_OK) == 0;
}

// Without them, the git that comes with macOS only asks to install them, each time it runs.
static bool has_developer_tools(void) {
    char *output;
    size_t length;
    int result = platform_filter((const char *const[]){"/usr/bin/xcode-select", "-p", NULL}, "", 0, &output, &length);
    free(output);

    return result == 0;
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
    size_t settings = 0;

    // The path of a program can have the sign too.
    while (arguments[settings] && arguments[settings][strcspn(arguments[settings], "/=")] == '=') {
        settings++;
    }

    char **environment = environment_without_git(arguments, settings);
    arguments += settings;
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

// Not with tmpfile, which blocks signals for a moment. If two threads do that at once, they can stay blocked.
static FILE *open_temporary(void) {
    char path[PATH_MAX];
    size_t length = confstr(_CS_DARWIN_USER_TEMP_DIR, path, sizeof path);
    bool fits = length > 0 && length <= sizeof path && strlcat(path, "swan-XXXXXX", sizeof path) < sizeof path;
    int file = fits ? mkostemp(path, O_CLOEXEC) : -1;

    if (file < 0) {
        return NULL;
    }

    unlink(path);
    FILE *stream = fdopen(file, "w+");

    if (!stream) {
        close(file);
    }

    return stream;
}

// Pipes would have to be written and read at the same time, which files don't need.
int platform_filter(const char *const *arguments, const char *input, size_t length, char **output,
                    size_t *output_length) {
    FILE *given = open_temporary();
    FILE *answered = open_temporary();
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
