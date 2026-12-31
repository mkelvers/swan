#include "seam.h"

#include "editor/text/allocate.h"

#include <libproc.h>
#include <math.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

Pending pending;
Busy longest;

double main_cpu_ms(void) {
    return (double)clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) / 1e6;
}

int thread_selfcounts(uint32_t kind, void *counts, size_t size); // In every macOS since 11, but in no header.

double main_instructions(void) {
    uint64_t counts[2] = {0};
    thread_selfcounts(1, counts, sizeof counts);

    return (double)counts[0];
}

double all_instructions(void) {
    struct rusage_info_v4 usage = {0};
    proc_pid_rusage(getpid(), RUSAGE_INFO_V4, (rusage_info_t *)&usage);

    return (double)usage.ri_instructions;
}

static int depth;

Turn turn_begin(uint64_t because) {
    Turn turn = {cause, main_cpu_ms(), depth++ == 0 ? main_instructions() : 0, now_ms()};
    cause = because;

    return turn;
}

void turn_end(Turn turn, const char *what) {
    double cpu = main_cpu_ms() - turn.cpu;

    if (--depth == 0) {
        double instructions = main_instructions() - turn.instructions;

        if (cpu > longest.cpu_ms) {
            longest = (Busy){cpu, instructions, what};
        }

        if (cpu >= 1) {
            Event event = event_begin("main.busy");
            event.began = turn.wall;
            json_text(&event.fields, "what", what);
            json_number(&event.fields, "cpu_ms", round(cpu * 100) / 100);
            json_number(&event.fields, "instructions", instructions);
            event_end(&event);
        }
    }

    cause = turn.cause;
}

typedef struct {
    void (*work)(void *);
    void (*done)(void *);
    void *context;
    uint64_t cause;
    uint64_t number;
    Site site;
    double worked;
} Job;

static void work(void *context) {
    Job *job = context;
    double start = now_ms();
    cause = job->cause;
    job->work(job->context);
    cause = 0;
    job->worked = now_ms() - start;
}

static void done(void *context) {
    Job *job = context;
    uint64_t before = cause;
    cause = job->cause;
    seen_site = job->site;
    Event event = event_begin("job.done");
    json_number(&event.fields, "job", (double)job->number);
    json_number(&event.fields, "worked_ms", round(job->worked * 10) / 10);
    event_now(&event);
    cause = before;
    pending.jobs--;
    Turn turn = turn_begin(job->cause);
    job->done(job->context);
    turn_end(turn, job->site.function);
    free(job);
}

void seen_platform_background(void (*function)(void *), void (*after)(void *), void *context) {
    Job *job = allocate(sizeof *job);
    *job = (Job){function, after, context, cause, 0, seen_site, 0};
    Event event = event_begin("job.started");
    job->number = event_now(&event);
    pending.jobs++;
    platform_background(work, done, job);
}

typedef struct {
    void (*work)(void *, size_t);
    void *context;
    uint64_t cause;
} Split;

static void part(void *context, size_t index) {
    const Split *split = context;
    uint64_t before = cause;
    cause = split->cause;
    split->work(split->context, index);
    cause = before;
}

void seen_platform_each(void (*function)(void *, size_t), void *context, size_t count) {
    Split split = {function, context, cause};
    Event event = event_begin("job.split");
    json_number(&event.fields, "parts", (double)count);
    platform_each(part, &split, count);
    event_end(&event);
}

typedef struct Timer {
    void (*callback)(void *);
    void *context;
    uint64_t cause;
    Site site;
    double due;
    bool counts;
    struct Timer *next;
} Timer;

static Timer *timers;

double next_timer(void) {
    double next = -1;

    for (Timer *timer = timers; timer; timer = timer->next) {
        double left = fmax(0, timer->due - now_ms());
        next = timer->counts && (next < 0 || left < next) ? left : next;
    }

    return next;
}

static void fire(void *context) {
    Timer *timer = context;
    Timer **link = &timers;

    while (*link != timer) {
        link = &(*link)->next;
    }

    *link = timer->next;
    uint64_t before = cause;
    cause = timer->cause;
    seen_site = timer->site;
    Event event = event_begin("timer.fired");
    event_now(&event);
    cause = before;
    Turn turn = turn_begin(timer->cause);
    timer->callback(timer->context);
    turn_end(turn, timer->site.function);
    free(timer);
}

void seen_platform_after(double seconds, void (*callback)(void *), void *context) {
    Timer *timer = allocate(sizeof *timer);
    const char *file = seen_site.file ? seen_site.file : "";
    // The timers of the others only end something that takes too long, or never end.
    bool counts = !strstr(file, "/blinking.c") && !strstr(file, "/trial.c") && !strstr(file, "/definitions.c");
    *timer = (Timer){callback, context, cause, seen_site, now_ms() + seconds * 1000, counts, timers};
    timers = timer;
    Event event = event_begin("timer.set");
    json_number(&event.fields, "seconds", seconds);
    event_now(&event);
    platform_after(seconds, fire, timer);
}

double seen_platform_time(void) {
    seen_site = (Site){0};

    return platform_time();
}

const char *seen_platform_empty_folder(void) {
    seen_site = (Site){0};

    return platform_empty_folder();
}

typedef struct Watch {
    void (*changed)(void *, const char *);
    void *context;
    PlatformWatch *real;
    struct Watch *next;
} Watch;

static Watch *watches;

static void changed(void *context, const char *path) {
    Watch *watch = context;
    Event event = event_begin("watch.changed");
    json_text(&event.fields, "path", path);
    uint64_t number = event_now(&event);
    pending.last_change = now_ms();
    Turn turn = turn_begin(number);
    watch->changed(watch->context, path);
    turn_end(turn, "watch.changed");
}

PlatformWatch *seen_platform_watch(const char *folder, void (*function)(void *, const char *), void *context) {
    Watch *watch = allocate(sizeof *watch);
    *watch = (Watch){function, context, NULL, watches};
    watches = watch;
    Event event = event_begin("watch.started");
    watch->real = platform_watch(folder, changed, watch);
    event_lost(&event, watch->real, "platform_watch");
    json_text(&event.fields, "path", folder);
    event_end(&event);

    return watch->real;
}

void seen_platform_unwatch(PlatformWatch *real) {
    Event event = event_begin("watch.stopped");

    if (real) {
        event_now(&event);
    } else {
        free(event.fields.bytes);
    }

    platform_unwatch(real);
}

void app_called(const char *file, int line, const char *caller, const char *name) {
    seen_site = (Site){file, line, caller};
    Event event = event_begin("app.call");
    json_text(&event.fields, "function", name);
    event_now(&event);
}
