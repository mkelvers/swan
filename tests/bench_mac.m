
#include "examples.h"

#import "platform/mac/window/window.h"

#include "app.h"

#include <libproc.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static double milliseconds(void) {
    return platform_time() * 1000;
}

static struct rusage_info_v4 usage_of(pid_t process) {
    struct rusage_info_v4 usage = {0};
    proc_pid_rusage(process, RUSAGE_INFO_V4, (rusage_info_t *)&usage);

    return usage;
}

static void make_file(const char *path, size_t megabytes, bool one_line) {
    static const char line[] = "    if (value != expected) { return report(name, value); } // checked\n";
    FILE *file = fopen(path, "w");
    CHECK(file);

    for (size_t written = 0; written < megabytes << 20; written += sizeof line - 1) {
        fwrite(line, 1, sizeof line - 1 - one_line, file);
    }

    CHECK(fclose(file) == 0);
}

enum { PART_COUNT = 16 };

// All of them work in C, so Swan has to read every one of them completely.
static void write_imports(FILE *file) {
    static const char *const frameworks[] = {
        "Accelerate", "ApplicationServices", "AudioToolbox", "AudioUnit", "Carbon", "CoreAudio", "CoreFoundation",
        "CoreGraphics", "CoreMedia", "CoreMIDI", "CoreServices", "CoreText", "CoreVideo", "DirectoryService",
        "DiskArbitration", "GSS", "Hypervisor", "ImageIO", "IOSurface", "Kerberos", "LDAP", "MediaToolbox", "OpenCL",
        "OpenDirectory", "OpenGL", "Security", "SystemConfiguration", "VideoToolbox", "vmnet",
    };
    fprintf(file, "\n");

    for (size_t i = 0; i < sizeof frameworks / sizeof *frameworks; i++) {
        fprintf(file, "#import <%s/%s.h>\n", frameworks[i], frameworks[i]);
    }

    for (int i = 0; i < PART_COUNT; i++) {
        fprintf(file, "#import \"part%d.h\"\n", i);
    }
}

static void make_importing(const char *path) {
    char *text;
    size_t length;
    make_file(path, 1, false);
    text = read_file(path, &length);
    FILE *file = fopen(path, "w");
    CHECK(file);
    write_imports(file);
    CHECK(fwrite(text, 1, length, file) == length && fclose(file) == 0);
    free(text);
}

typedef struct {
    double *times;
    int count;
} Samples;

static int by_time(const void *a, const void *b) {
    double x = *(const double *)a;
    double y = *(const double *)b;

    return (x > y) - (x < y);
}

static void report(const char *name, Samples samples) {
    qsort(samples.times, (size_t)samples.count, sizeof *samples.times, by_time);
    printf("    %-22s median %7.3f ms   worst %7.3f ms\n", name, samples.times[samples.count / 2],
           samples.times[samples.count - 1]);
}

static void draw(Renderer *renderer, id<MTLTexture> target) {
    id<MTLCommandBuffer> commands = [renderer.queue commandBuffer];
    [renderer draw:app_draw() into:target with:commands];
    [commands commit];
}

static id<MTLTexture> open_to_draw(const char *path, Renderer *renderer) {
    double start = milliseconds();
    app_start(path);
    app_resize(1400, 900, 2);
    app_set_active(true);
    printf("    %-22s        %7.1f ms\n", "open", milliseconds() - start);

    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                         width:2800
                                                                                        height:1800
                                                                                     mipmapped:NO];
    descriptor.usage = MTLTextureUsageRenderTarget;
    descriptor.storageMode = MTLStorageModePrivate;
    id<MTLTexture> target = [renderer.device newTextureWithDescriptor:descriptor];
    draw(renderer, target);

    return target;
}

// Between the keys, the background goes on. What it leaves for the main thread makes the next key wait, so it counts.
static void type(const char *name, Renderer *renderer, id<MTLTexture> target) {
    enum { COUNT = 200 };
    double times[COUNT];

    for (int i = 0; i < COUNT; i++) {
        @autoreleasepool {
            double start = milliseconds();

            while (CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, true) == kCFRunLoopRunHandledSource) {
            }

            app_text("x", 1, NO_REPLACEMENT, NO_REPLACEMENT);
            draw(renderer, target);
            times[i] = milliseconds() - start;
            usleep(10000);
        }
    }

    report(name, (Samples){times, COUNT});
}

static void type_name(const char *name, const char *before, const char *after, Renderer *renderer,
                      id<MTLTexture> target) {
    app_command(COMMAND_DOCUMENT_START);
    app_text(before, strlen(before), NO_REPLACEMENT, NO_REPLACEMENT);
    app_text(after, strlen(after), NO_REPLACEMENT, NO_REPLACEMENT);

    for (size_t i = 0; i < strlen(after); i++) {
        app_command(COMMAND_LEFT);
    }

    type(name, renderer, target);
}

static void measure_imports(const char *path) {
    window_open();
    Renderer *renderer = [window_view() valueForKey:@"renderer"];
    id<MTLTexture> target = open_to_draw(path, renderer);
    type("type and draw", renderer, target);
    type_name("type in \"a.h\"", "#import \"", "\"\n", renderer, target);
    type_name("type in <a/a.h>", "#import <CoreText/", ">\n", renderer, target);
}

static void measure(const char *path) {
    enum { COUNT = 200 };
    double times[COUNT];
    Samples samples = {times, COUNT};
    window_open();
    Renderer *renderer = [window_view() valueForKey:@"renderer"];
    id<MTLTexture> target = open_to_draw(path, renderer);
    double start;

    for (int i = 0; i < COUNT; i++) {
        @autoreleasepool {
            start = milliseconds();
            app_text("x", 1, NO_REPLACEMENT, NO_REPLACEMENT);
            draw(renderer, target);
            times[i] = milliseconds() - start;
        }
    }

    report("type and draw", samples);
    app_command(COMMAND_DOCUMENT_END);

    for (int i = 0; i < COUNT; i++) {
        @autoreleasepool {
            start = milliseconds();
            app_text("x", 1, NO_REPLACEMENT, NO_REPLACEMENT);
            draw(renderer, target);
            times[i] = milliseconds() - start;
        }
    }

    report("type at the end", samples);
    app_command(COMMAND_DOCUMENT_START);

    for (int i = 0; i < COUNT; i++) {
        @autoreleasepool {
            start = milliseconds();
            app_scroll(0, 57);
            draw(renderer, target);
            times[i] = milliseconds() - start;
        }
    }

    report("scroll and draw", samples);
    app_command(COMMAND_FIND);
    start = milliseconds();
    app_text("not in there", 12, NO_REPLACEMENT, NO_REPLACEMENT);
    printf("    %-22s        %7.1f ms\n", "search everything", milliseconds() - start);
}

static void run_apart(const char *self, const char *how, const char *label, const char *path) {
    printf("  %s\n", label);
    fflush(stdout);
    char *const arguments[] = {(char *)self, (char *)how, (char *)path, NULL};
    pid_t child;
    int status;
    CHECK(posix_spawn(&child, self, NULL, NULL, arguments, environ) == 0);
    CHECK(waitpid(child, &status, 0) == child && status == 0);
}

static void measure_apart(const char *self, const char *label, const char *path) {
    run_apart(self, "--measure", label, path);
}

// Each has a home of its own, or Swan would ask about the unsaved changes of the one before.
static void measure_importing(const char *self, const char *label, const char *home, const char *name) {
    char path[4096];
    CHECK(platform_make_folder(home));
    use_only(home, "\"c\", \"objc\"");

    for (int i = 0; i < PART_COUNT; i++) {
        snprintf(path, sizeof path, "%s/part%d.h", home, i);
        make_file(path, 1, false);
        CHECK(truncate(path, 100 << 10) == 0);
    }

    snprintf(path, sizeof path, "%s/%s", home, name);
    make_importing(path);
    run_apart(self, "--measure-imports", label, path);
    platform_delete_folder(home);
}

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

static void measure_launch(const char *app, const char *path) {
    double best = 1e9;
    double worst = 0;

    for (int i = 0; i < 5; i++) {
        char *const arguments[] = {(char *)app, (char *)path, NULL};
        pid_t child;
        double start = milliseconds();
        CHECK(posix_spawn(&child, app, NULL, NULL, arguments, environ) == 0);

        while (!window_on_screen(child)) {
            CHECK(milliseconds() - start < 10000);
            usleep(500);
        }

        double elapsed = milliseconds() - start;
        best = fmin(best, elapsed);
        worst = fmax(worst, elapsed);

        // Past the point where the cursor stops blinking, nothing should happen.
        if (i == 4) {
            sleep(12);
            struct rusage_info_v4 before = usage_of(child);
            sleep(5);
            struct rusage_info_v4 after = usage_of(child);
            uint64_t busy = after.ri_user_time + after.ri_system_time - before.ri_user_time - before.ri_system_time;
            printf("    %-22s        %7.1f MB\n", "memory", (double)after.ri_phys_footprint / 1048576);
            printf("    %-24s      %7.3f ms of work, %llu wakeups in 5 s\n", "idle (keep mouse still)", (double)busy * 125 / 3 / 1e6,
                   after.ri_interrupt_wkups + after.ri_pkg_idle_wkups - before.ri_interrupt_wkups -
                       before.ri_pkg_idle_wkups);
        }

        kill(child, SIGTERM);
        waitpid(child, NULL, 0);
    }

    printf("    %-22s fastest %6.0f ms   slowest %5.0f ms\n", "window on screen", best, worst);
}

int main(int count, char **arguments) {
    @autoreleasepool {
        CHECK(count > 2);
        [NSApplication sharedApplication];

        if (strcmp(arguments[1], "--measure") == 0) {
            measure(arguments[2]);
            return 0;
        }

        if (strcmp(arguments[1], "--measure-imports") == 0) {
            measure_imports(arguments[2]);
            return 0;
        }

        char path[4096];
        use_only(arguments[2], "\"c\"");
        snprintf(path, sizeof path, "%s/file.c", arguments[2]);
        make_file(path, 1, false);
        printf("  launch with a 1 MB file\n");
        measure_launch(arguments[1], path);
        measure_apart(arguments[0], "1 MB file", path);
        make_file(path, 100, false);
        measure_apart(arguments[0], "100 MB file", path);
        make_file(path, 1024, false);
        measure_apart(arguments[0], "1 GB file", path);
        make_file(path, 50, true);
        measure_apart(arguments[0], "50 MB on a single line", path);
        unlink(path);
        snprintf(path, sizeof path, "%s/plain", arguments[2]);
        measure_importing(arguments[0], "1 MB file with 45 imports", path, "file.c");
        snprintf(path, sizeof path, "%s/header", arguments[2]);
        measure_importing(arguments[0], "the same as a header, which can be C or Objective-C", path, "file.h");
    }
}
