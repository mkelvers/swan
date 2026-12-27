#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <dispatch/dispatch.h>
#include <pwd.h>
#include <string.h>
#include <unistd.h>

#define SHELL_SECONDS 5
#define SYSTEM_PATH "/usr/bin:/bin:/usr/sbin:/sbin"

static struct {
    void (*found)(void); // NULL if the shell isn't running.
    PlatformProcess *process;
    char *text;
    size_t length;
} shell;

// What else the shell prints comes before it.
static void use_path(char *text) {
    char *path = NULL;

    for (char *line; (line = strsep(&text, "\n"));) {
        path = strncmp(line, "PATH=/", 6) == 0 ? line + 5 : path;
    }

    if (path) {
        setenv("PATH", path, 1);
    }
}

static void finish(void) {
    void (*found)(void) = shell.found;

    if (shell.text) {
        shell.text[shell.length] = 0;
        use_path(shell.text);
    }

    if (shell.process) {
        platform_stop(shell.process);
    }

    free(shell.text);
    memset(&shell, 0, sizeof shell);
    found();
}

static void hear(void *context, const char *bytes, size_t length) {
    (void)context;
    shell.text = reallocate(shell.text, shell.length + length + 1);
    memcpy(shell.text + shell.length, bytes, length);
    shell.length += length;
}

static void ended(void *context) {
    (void)context;
    shell.process = NULL;
    finish();
}

static void out_of_time(void *context) {
    (void)context;

    if (shell.found) {
        finish();
    }
}

void platform_find_programs(void (*found)(void)) {
    const char *path = getenv("PATH");
    const char *program = getenv("SHELL");
    const struct passwd *user = program ? NULL : getpwuid(getuid());
    program = user ? user->pw_shell : program;

    // Any other PATH comes from a terminal already.
    if ((path && strcmp(path, SYSTEM_PATH) != 0) || !program) {
        found();
        return;
    }

    // Many people change their PATH only for shells that they type in. Each shell prints it in its own way, but env doesn't.
    const char *const arguments[] = {program, "-ilc", "/usr/bin/env", NULL};
    shell.found = found;
    shell.process = platform_start(arguments, "/", hear, ended, NULL);

    if (shell.process) {
        dispatch_time_t limit = dispatch_time(DISPATCH_TIME_NOW, SHELL_SECONDS * (int64_t)NSEC_PER_SEC);
        dispatch_after_f(limit, dispatch_get_main_queue(), NULL, out_of_time);
    } else {
        finish();
    }
}
