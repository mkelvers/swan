#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define STOP_SECONDS 2

extern char **environ;

struct PlatformProcess {
    void (*output)(void *context, const char *bytes, size_t length);
    void (*ended)(void *context);
    void *context;
    pid_t child;
    int input;
    int answers;
    dispatch_queue_t writer;
    bool stopped;
    bool gone;
    int users;
};

typedef struct {
    PlatformProcess *process;
    char *bytes;
    size_t length;
} Part;

static Part *new_part(PlatformProcess *process, char *bytes, size_t length) {
    Part *part = allocate(sizeof *part);
    *part = (Part){process, bytes, length};

    return part;
}

static void free_process(void *context) {
    PlatformProcess *process = context;

    if (process->input >= 0) {
        close(process->input);
    }

    close(process->answers);
    free(process);
}

static void leave(PlatformProcess *process) {
    if (--process->users == 0) {
        dispatch_queue_t writer = process->writer;
        // Bytes that are still being written use the process.
        dispatch_async_f(writer, process, free_process);
        dispatch_release(writer);
    }
}

static void deliver(void *context) {
    Part *part = context;

    if (!part->process->stopped) {
        part->process->output(part->process->context, part->bytes, part->length);
    }

    free(part->bytes);
    free(part);
}

static void finish(void *context) {
    PlatformProcess *process = context;
    waitpid(process->child, NULL, 0);
    process->gone = true;

    if (!process->stopped) {
        process->ended(process->context);
    }

    leave(process);
}

static void *read_answers(void *context) {
    PlatformProcess *process = context;
    char bytes[65536];
    ssize_t length;

    while ((length = read(process->answers, bytes, sizeof bytes)) > 0 || (length < 0 && errno == EINTR)) {
        if (length > 0) {
            char *copy = memcpy(allocate((size_t)length), bytes, (size_t)length);
            dispatch_async_f(dispatch_get_main_queue(), new_part(process, copy, (size_t)length), deliver);
        }
    }

    // A program that no longer answers is of no use, even if it still runs.
    kill(process->child, SIGKILL);
    siginfo_t info;

    // Only the main thread collects the program, so that nobody signals a number that already belongs to another one.
    while (waitid(P_PID, (id_t)process->child, &info, WEXITED | WNOWAIT) < 0 && errno == EINTR) {
    }

    dispatch_async_f(dispatch_get_main_queue(), process, finish);

    return NULL;
}

static pid_t spawn(const char *const *arguments, const char *folder, int input, int output) {
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    posix_spawn_file_actions_init(&actions);
    posix_spawnattr_init(&attributes);
    posix_spawn_file_actions_adddup2(&actions, input, STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&actions, output, STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addchdir_np(&actions, folder);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_CLOEXEC_DEFAULT);
    pid_t child;
    int result = posix_spawnp(&child, arguments[0], &actions, &attributes, (char *const *)arguments, environ);
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attributes);

    return result == 0 ? child : -1;
}

static bool open_pipe(int ends[2]) {
    if (pipe(ends) != 0) {
        return false;
    }

    // Without this, other programs that Swan starts would keep the pipe open.
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);

    return true;
}

PlatformProcess *platform_start(const char *const *arguments, const char *folder,
                                void (*output)(void *context, const char *bytes, size_t length),
                                void (*ended)(void *context), void *context) {
    int input[2];
    int answers[2];

    if (!open_pipe(input)) {
        return NULL;
    }

    if (!open_pipe(answers)) {
        close(input[0]);
        close(input[1]);
        return NULL;
    }

    pid_t child = spawn(arguments, folder, input[0], answers[1]);
    close(input[0]);
    close(answers[1]);

    if (child < 0) {
        close(input[1]);
        close(answers[0]);
        return NULL;
    }

    // Writing to a program that is gone must fail instead of ending Swan.
    fcntl(input[1], F_SETNOSIGPIPE, 1);
    PlatformProcess *process = allocate(sizeof *process);
    *process = (PlatformProcess){.output = output,
                                 .ended = ended,
                                 .context = context,
                                 .child = child,
                                 .input = input[1],
                                 .answers = answers[0],
                                 .writer = dispatch_queue_create("swan.process", DISPATCH_QUEUE_SERIAL),
                                 .users = 1};
    pthread_t reader;

    if (pthread_create(&reader, NULL, read_answers, process) != 0) {
        kill(child, SIGKILL);
        waitpid(child, NULL, 0);
        leave(process);
        return NULL;
    }

    pthread_detach(reader);

    return process;
}

static void write_part(void *context) {
    Part *part = context;
    size_t written = 0;

    while (written < part->length) {
        ssize_t count = write(part->process->input, part->bytes + written, part->length - written);

        if (count < 0 && errno != EINTR) {
            break;
        }

        written += count > 0 ? (size_t)count : 0;
    }

    free(part->bytes);
    free(part);
}

void platform_send(PlatformProcess *process, char *bytes, size_t length) {
    dispatch_async_f(process->writer, new_part(process, bytes, length), write_part);
}

static void close_input(void *context) {
    PlatformProcess *process = context;
    close(process->input);
    process->input = -1;
}

static void stop_waiting(void *context) {
    PlatformProcess *process = context;

    if (!process->gone) {
        kill(process->child, SIGKILL);
    }

    leave(process);
}

void platform_stop(PlatformProcess *process) {
    process->stopped = true;
    process->users++;
    dispatch_async_f(process->writer, process, close_input);
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(STOP_SECONDS * NSEC_PER_SEC)),
                     dispatch_get_main_queue(), process, stop_waiting);
}
