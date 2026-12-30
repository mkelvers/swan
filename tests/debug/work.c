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
