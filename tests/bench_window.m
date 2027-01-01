#include "bench.h"
#include "examples.h"

#import <AppKit/AppKit.h>

#include <math.h>
#include <signal.h>
#include <sys/wait.h>

static bool window_on_screen(pid_t process) {
    NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly, kCGNullWindowID));

    for (NSDictionary *window in windows) {
        bool ours = [window[(id)kCGWindowOwnerPID] intValue] == process && [window[(id)kCGWindowLayer] intValue] == 0;

        if (ours && [window[(id)kCGWindowBounds][@"Height"] doubleValue] > 100) {
            return true;
        }
    }

    return false;
}

static bool measure_launch(const char *app, const char *path) {
    double best = 1e9;
    double worst = 0;

    for (int i = 0; i < 5; i++) {
        char *const arguments[] = {(char *)app, (char *)path, NULL};
        pid_t child;
        double start = milliseconds();
        CHECK(posix_spawn(&child, app, NULL, NULL, arguments, environ) == 0);

        while (!window_on_screen(child)) {
            if (milliseconds() - start > 10000) {
                printf("    The window never came on the screen. An app in full screen can keep it away.\n");
                kill(child, SIGTERM);
                waitpid(child, NULL, 0);
                return false;
            }

            usleep(500);
        }

        double elapsed = milliseconds() - start;
        best = fmin(best, elapsed);
        worst = fmax(worst, elapsed);

        if (i == 4) {
            measure_rest(child);
        }

        kill(child, SIGTERM);
        waitpid(child, NULL, 0);
    }

    printf("    %-22s fastest %6.0f ms   slowest %5.0f ms\n", "window on screen", best, worst);
    return true;
}

int main(int count, char **arguments) {
    @autoreleasepool {
        CHECK(count == 3);
        char path[4096];
        use_c(arguments[2]);
        snprintf(path, sizeof path, "%s/file.c", arguments[2]);
        make_file(path, 1, false);
        printf("  launch with a 1 MB file, keep the mouse still\n");
        bool launched = measure_launch(arguments[1], path);
        unlink(path);
        return launched ? 0 : 1;
    }
}
