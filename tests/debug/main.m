// swan-debug: the shared code and the real Mac code, with a window that never shows. debug.py starts it, reads its events
// from file 3 and writes its inputs to its standard input, one JSON object for each line.
#include "inputs.h"

#import <objc/runtime.h>
#import "outside.h"
#import "platform/mac/menus.h"
#import "platform/mac/window/window.h"

#include "app.h"
#include "screen.h"
#include "seam.h"
#include "sides.h"
#include "language/server/connection.h"
#include "state.h"

#include <fcntl.h>
#include <libproc.h>
#include <math.h>
#include <poll.h>
#include <pthread/introspection.h>
#include <pthread.h>
#include <pwd.h>
#include <signal.h>
#include <stdatomic.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

enum { EVENTS = 3 };

bool records_text;
static _Atomic double alive; // When the main thread last came round, or 0 while it may wait.
static double hang_ms = 15000;
static pthread_introspection_hook_t next_hook;
static pid_t parent;

const char *__asan_default_options(void);
const char *__asan_default_options(void) {
    return "abort_on_error=1:handle_abort=0:handle_segv=0:handle_sigbus=0:handle_sigill=0:handle_sigfpe=0:"
           "detect_leaks=0";
}

const char *__ubsan_default_options(void);
const char *__ubsan_default_options(void) {
    return "abort_on_error=1:print_stacktrace=1";
}

static void end_alone(void) {
    if (getppid() != parent) {
        _exit(1); // Nobody is left who could stop this one.
    }
}

// Another program has to look at one that crashed or hangs. The line break ends an event that was half written.
static void stop_here(const char *what, int number) {
    char line[128];
    int length = snprintf(line, sizeof line, "\n{\"stopped\":\"%s\",\"signal\":%d}\n", what, number);
    write(EVENTS, line, (size_t)length);

    for (;;) {
        end_alone();
        usleep(200000);
    }
}

static void crashed(int number) {
    stop_here("crash", number);
}

// A thread that has used up its stack needs another one to say so.
static void catch_overflow(void) {
    static _Thread_local bool ready;

    if (!ready) {
        // Mapped, because the memory checks unmap it when the thread ends.
        size_t size = 64 * 1024;
        void *bytes = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        ready = bytes != MAP_FAILED && sigaltstack(&(stack_t){.ss_sp = bytes, .ss_size = size}, NULL) == 0;
    }
}

// Every thread, also those that the system makes for a queue.
static void thread_changed(unsigned event, pthread_t thread, void *address, size_t size) {
    if (event == PTHREAD_INTROSPECTION_THREAD_START) {
        catch_overflow();
    }

    if (next_hook) {
        next_hook(event, thread, address, size);
    }
}

static void catch_crashes(void) {
    static const int signals[] = {SIGABRT, SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGFPE};
    catch_overflow();
    next_hook = pthread_introspection_hook_install(thread_changed);

    for (size_t i = 0; i < sizeof signals / sizeof *signals; i++) {
        sigaction(signals[i], &(struct sigaction){.sa_handler = crashed, .sa_flags = SA_ONSTACK}, NULL);
    }
}

static void *guard_main(void *unused) {
    for (;;) {
        usleep(200000);
        double last = alive;
        end_alone();

        if (last > 0 && now_ms() - last > hang_ms) {
            stop_here("hang", 0);
        }
    }
}

static char *read_line(bool wait) {
    static char *bytes;
    static size_t length;
    static size_t capacity;

    for (;;) {
        char *end = length ? memchr(bytes, '\n', length) : NULL;
        struct pollfd input = {.fd = STDIN_FILENO, .events = POLLIN};

        if (end) {
            char *line = strndup(bytes, (size_t)(end - bytes));
            length -= (size_t)(end + 1 - bytes);
            memmove(bytes, end + 1, length);
            return line;
        }

        if (!wait && poll(&input, 1, 0) <= 0) {
            return NULL;
        }

        if (length + 65536 > capacity) {
            capacity = (length + 65536) * 2;
            bytes = realloc(bytes, capacity);
        }

        ssize_t count = read(STDIN_FILENO, bytes + length, 65536);

        if (count <= 0) {
            _exit(1);
        }

        length += (size_t)count;
    }
}

char *next_answer(void) {
    alive = 0;
    char *line = read_line(true);
    alive = now_ms();
    yyjson_doc *document = yyjson_read(line, strlen(line), 0);
    yyjson_val *root = yyjson_doc_get_root(document);
    const char *text = yyjson_get_str(yyjson_obj_get(root, "text"));

    if (!yyjson_equals_str(yyjson_obj_get(root, "do"), "answer")) {
        Event event = event_begin("dialog.answered");
        event_failed(&event, "the next input isn't an answer");
        event_now(&event);
        _exit(3);
    }

    char *answer = text && *text ? strdup(text) : NULL;
    yyjson_doc_free(document);
    free(line);

    return answer;
}

void pump(double seconds) {
    double start = now_ms();

    do {
        alive = now_ms();

        @autoreleasepool {
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, seconds > 0 ? 0.01 : 0, true);
        }

        if (pending.dirty && !pending.quit) {
            draw_now();
        }
    } while (now_ms() - start < seconds * 1000);
}

static bool server_starts(void) {
    return app.server && app.server->process && !app.server->ready;
}

static bool server_reads(void) {
#if __has_include("language/server/search.h")
    return server_is_searching(app.server);
#else
    // An older checkout.
    return app.server && app.server->references.unread > 0;
#endif
}

// What Swan still waits for, or NULL.
static const char *busy_with(void) {
    return pending.quit                             ? NULL
           : pending.jobs > 0                       ? "background work"
           : pending.requests > 0                   ? "an answer of the language server"
           : server_starts()                        ? "the start of the language server"
           : server_reads()                         ? "files that the language server reads"
           : pending.progress > 0                   ? "the language server, which says it is working"
           : next_timer() >= 0                      ? "a timer"
           : pending.dirty                          ? "drawing"
           : now_ms() - pending.last_change < 300   ? "changes on the disk"
                                                    : NULL;
}

static const char *settle(double seconds) {
    double start = now_ms();

    do {
        pump(0.01);
    } while (busy_with() && now_ms() - start < seconds * 1000);

    return busy_with();
}

static void tell_state(void) {
    Event event = event_begin("state.full");

    if (event.kind) {
        describe_state(&event.fields);
    }

    event_now(&event);
}

static void run_line(const char *line) {
    yyjson_doc *document = yyjson_read(line, strlen(line), 0);
    yyjson_val *input = yyjson_doc_get_root(document);
    Event received = event_begin("input.received");
    json_raw(&received.fields, "input", document ? line : "null", document ? strlen(line) : 4);
    uint64_t number = event_now(&received);
    cause = number;
    longest = (Busy){0};
    Event done = event_begin("input.done");
    double cpu = main_cpu_ms();
    double instructions = main_instructions();
    double all = all_instructions();
    const char *problem;

    if (has_turns(input)) {
        problem = run_input(input);
    } else {
        Turn turn = turn_begin(number);
        problem = run_input(input);
        turn_end(turn, "input");
    }

    double effect = now_ms() - done.began;
    double sync_cpu = main_cpu_ms() - cpu;
    double sync_instructions = main_instructions() - instructions;
    yyjson_val *wants = yyjson_obj_get(input, "settle");
    yyjson_val *seconds = yyjson_obj_get(input, "seconds");
    bool question = yyjson_equals_str(yyjson_obj_get(input, "do"), "get");
    const char *waiting = NULL;

    if (!question) {
        tell_state();
    }

    if (!question && !yyjson_is_false(wants) && !pending.quit) {
        waiting = settle(yyjson_is_num(seconds) ? yyjson_get_num(seconds) : 20);
        tell_state();
    }

    struct rusage_info_v4 usage = {0};
    proc_pid_rusage(getpid(), RUSAGE_INFO_V4, (rusage_info_t *)&usage);
    cause = number;
    json_number(&done.fields, "input", (double)number);
    json_text(&done.fields, "do", yyjson_get_str(yyjson_obj_get(input, "do")));
    json_number(&done.fields, "effect_ms", round(effect * 100) / 100);
    json_number(&done.fields, "effect_cpu_ms", round(sync_cpu * 100) / 100);
    json_number(&done.fields, "effect_instructions", sync_instructions);
    json_number(&done.fields, "main_cpu_ms", round((main_cpu_ms() - cpu) * 100) / 100);
    json_number(&done.fields, "main_instructions", main_instructions() - instructions);
    json_number(&done.fields, "all_instructions", all_instructions() - all);
    json_text(&done.fields, "longest_block", longest.what);
    json_number(&done.fields, "longest_block_cpu_ms", round(longest.cpu_ms * 100) / 100);
    json_number(&done.fields, "longest_block_instructions", longest.instructions);
    json_number(&done.fields, "memory_mb", (double)(usage.ri_phys_footprint >> 20));
    json_number(&done.fields, "peak_memory_mb", (double)(usage.ri_lifetime_max_phys_footprint >> 20));
    json_flag(&done.fields, "settled", !waiting);
    json_text(&done.fields, "waiting_for", waiting);
    json_flag(&done.fields, "quits", pending.quit);

    const char *refused = what_was_refused();

    if (refused && !problem) {
        problem = "Swan passed it on to macOS, which a run never reaches";
    }

    if (problem || !document) {
        event_failed(&done, document ? problem : "it isn't a JSON object");
    }

    event_end(&done);
    cause = pending.quit ? number : 0;
    yyjson_doc_free(document);
}

// The system shortens some paths, such as /private/tmp to /tmp.
static bool lies_in(const char *path, const char *home) {
    char real[PATH_MAX];
    size_t length = strlen(home);

    return path && realpath(path, real) && strncmp(real, home, length) == 0 && (real[length] == '/' || !real[length]);
}

static bool same_folder(const char *one, const char *other) {
    struct stat first;
    struct stat second;

    return stat(one, &first) != 0 || stat(other, &second) != 0 ||
           (first.st_dev == second.st_dev && first.st_ino == second.st_ino);
}

static bool isolated(const char *home) {
    const char *now = getenv("HOME");
    char *config = platform_config_folder();
    char *data = platform_data_folder();
    const struct passwd *user = getpwuid(getuid());
    bool ok = now && strcmp(now, home) == 0 && user && !same_folder(home, user->pw_dir) &&
              lies_in(NSHomeDirectory().fileSystemRepresentation, home) && lies_in(config, home) && lies_in(data, home) &&
              [NSPasteboard.generalPasteboard isKindOfClass:Clipboard.class] && window_view().window.frameAutosaveName.length == 0 &&
              !window_view().window.visible;
    free(config);
    free(data);

    return ok;
}

int main(int count, char **arguments) {
    if (count != 6) {
        fputs("debug.py starts this program: home folder-of-resources first-number timing|all hang-seconds\n", stderr);
        return 2;
    }

    @autoreleasepool {
        events_start(EVENTS, strtoull(arguments[3], NULL, 10), strcmp(arguments[4], "timing") == 0);
        fcntl(EVENTS, F_SETFD, FD_CLOEXEC); // Not for the programs that Swan starts.
        hang_ms = atof(arguments[5]) * 1000;
        records_text = getenv("SWAN_DEBUG_TEXT");
        parent = getppid();
        catch_crashes();
        Event started = event_begin("run.started");

        if (can_reach_outside()) {
            event_failed(&started, "nothing keeps it from the other programs and the clipboard of the user");
            event_now(&started);
            return 2;
        }

        [NSUserDefaults.standardUserDefaults registerDefaults:@{@"NSTreatUnknownArgumentsAsOpen" : @"NO"}];
        [NSApplication sharedApplication];
        NSApp.activationPolicy = NSApplicationActivationPolicyProhibited;
        stay_inside();
        window_open();
        // The window of another checkout can have a name, and macOS writes its place into the real preferences.
        [window_view().window setFrameAutosaveName:@""];
        json_text(&started.fields, "home", arguments[1]);
        json_text(&started.fields, "resources", arguments[2]);
        json_number(&started.fields, "pid", getpid());

        if (!isolated(arguments[1])) {
            event_failed(&started, "it isn't isolated from the settings, clipboard and files of the user");
            event_now(&started);
            return 2;
        }

        uint64_t begun = event_now(&started);
#ifdef app_prepare // An older checkout has no such function.
        app_prepare();
#endif
        pthread_t guard;
        alive = now_ms();
        pthread_create(&guard, NULL, guard_main, NULL);
        build_menus();

        for (NSMenuItem *menu in NSApp.mainMenu.itemArray) {
            for (NSMenuItem *item in menu.submenu.itemArray) {
                item.allowsAutomaticKeyEquivalentLocalization = NO; // For the keyboard of the user.
            }
        }

        // Closing the window ends the app.
        [NSNotificationCenter.defaultCenter addObserverForName:NSWindowWillCloseNotification
                                                        object:window_view().window
                                                         queue:nil
                                                    usingBlock:^(NSNotification *closing) {
                                                        seen_platform_quit();
                                                    }];
        yyjson_doc *document = NULL;
        char *first = read_line(true);
        document = yyjson_read(first, strlen(first), 0);
        yyjson_val *paths = yyjson_obj_get(yyjson_doc_get_root(document), "paths");
        const char *list[64];
        size_t length = yyjson_arr_size(paths) < 64 ? yyjson_arr_size(paths) : 64;

        for (size_t i = 0; i < length; i++) {
            list[i] = yyjson_get_str(yyjson_arr_get(paths, i));
        }

        Turn turn = turn_begin(begun);
        app_start(list, length);
        [window_view() syncWithWindow];
        show_window_for_debugging(1200, 800);
        app_set_active(true);
        app_set_dark(false);
        turn_end(turn, "start");
        run_line("{\"do\":\"settle\"}");

        while (!pending.quit) {
            char *line = read_line(false);

            if (line) {
                // AppKit has one around each event too.
                @autoreleasepool {
                    run_line(line);
                }

                free(line);
            } else {
                pump(0.01);
            }
        }

        app_stop();
        pump(0.3);
        Event ended = event_begin("run.stopped");
        event_now(&ended);
        _exit(0);
    }
}
