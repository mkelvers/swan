#pragma once

#include "test.h"

#include <libproc.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static inline double milliseconds(void) {
    return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e6;
}

static inline void make_file(const char *path, size_t megabytes, bool one_line) {
    static const char line[] = "    if (value != expected) { return report(name, value); } // checked\n";
    FILE *file = fopen(path, "w");
    CHECK(file);

    for (size_t written = 0; written < megabytes << 20; written += sizeof line - 1) {
        fwrite(line, 1, sizeof line - 1 - one_line, file);
    }

    CHECK(fclose(file) == 0);
}

static inline struct rusage_info_v4 usage_of(pid_t process) {
    struct rusage_info_v4 usage = {0};
    CHECK(proc_pid_rusage(process, RUSAGE_INFO_V4, (rusage_info_t *)&usage) == 0);

    return usage;
}

static inline void stop(pid_t child) {
    int status;
    CHECK(kill(child, SIGTERM) == 0 && waitpid(child, &status, 0) == child);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM);
}

static inline void measure_rest(pid_t process) {
    // The cursor stops blinking within this time, and then nothing should happen.
    sleep(12);
    struct rusage_info_v4 before = usage_of(process);
    sleep(5);
    struct rusage_info_v4 after = usage_of(process);
    CHECK(waitpid(process, NULL, WNOHANG) == 0);
    uint64_t busy = after.ri_user_time + after.ri_system_time - before.ri_user_time - before.ri_system_time;
    printf("    %-22s        %7.1f MB\n", "memory", (double)after.ri_phys_footprint / 1048576);
    printf("    %-22s        %7.3f ms of work, %llu wakeups in 5 s\n", "idle", (double)busy * 125 / 3 / 1e6,
           after.ri_interrupt_wkups + after.ri_pkg_idle_wkups - before.ri_interrupt_wkups - before.ri_pkg_idle_wkups);
}
