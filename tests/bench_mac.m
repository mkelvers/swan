#include "bench.h"
#include "examples.h"
#include "screen.h"

// The real launch, so that a change to it can't be missing here.
#define main main_of_swan
#import "platform/mac/main.m"
#undef main

#import <objc/runtime.h>

#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>

enum { FIRST_FRAME = 10 };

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

static id<MTLTexture> make_target(Renderer *renderer, NSUInteger width, NSUInteger height) {
    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                         width:width
                                                                                        height:height
                                                                                     mipmapped:NO];
    descriptor.usage = MTLTextureUsageRenderTarget;
    descriptor.storageMode = MTLStorageModePrivate;

    return [renderer.device newTextureWithDescriptor:descriptor];
}

static id<MTLCommandBuffer> draw(Renderer *renderer, id<MTLTexture> target) {
    id<MTLCommandBuffer> commands = [renderer.queue commandBuffer];
    [renderer draw:app_draw() into:target with:commands];
    [commands commit];

    return commands;
}

static CGFloat scale_of_most_screens(NSWindow *window, SEL selector) {
    return 2;
}

static NSRect frame_as_asked(NSWindow *window, SEL selector, NSRect frame, NSScreen *screen) {
    return frame;
}

static BOOL forget_frame(NSWindow *window, SEL selector, NSString *name) {
    return YES;
}

static bool asked_to_draw;

static void note_request(id view, SEL selector, BOOL needed) {
    asked_to_draw |= needed;
}

static void launch(const char *path) {
    fcntl(FIRST_FRAME, F_SETFD, FD_CLOEXEC); // A program that Swan starts would keep it open.
    method_setImplementation(class_getInstanceMethod(NSWindow.class, @selector(backingScaleFactor)),
                             (IMP)scale_of_most_screens);
    // Without a screen, macOS makes the window as small as it can be.
    method_setImplementation(class_getInstanceMethod(NSWindow.class, @selector(constrainFrameRect:toScreen:)),
                             (IMP)frame_as_asked);
    // Without a screen, AppKit never asks a view to draw, nor forgets that it needs to.
    Method request = class_getInstanceMethod(NSView.class, @selector(setNeedsDisplay:));
    class_addMethod(EditorView.class, @selector(setNeedsDisplay:), (IMP)note_request, method_getTypeEncoding(request));
    AppDelegate *delegate = [[AppDelegate alloc] initWithURLs:@[ [NSURL fileURLWithPath:@(path)] ]];
    NSNotification *launched = [NSNotification notificationWithName:NSApplicationDidFinishLaunchingNotification object:NSApp];
    [delegate applicationWillFinishLaunching:launched];
    [delegate applicationDidFinishLaunching:launched];
    app_set_active(true);

    EditorView *view = window_view();
    Renderer *renderer = [view valueForKey:@"renderer"];
    NSSize size = [view convertSizeToBacking:view.bounds.size];
    CHECK(size.width == 1800 && size.height == 1280);
    id<MTLTexture> target = make_target(renderer, (NSUInteger)size.width, (NSUInteger)size.height);
    asked_to_draw = false;
    id<MTLCommandBuffer> first = draw(renderer, target);
    [first waitUntilCompleted];
    CHECK(first.status == MTLCommandBufferStatusCompleted);
    CHECK(write(FIRST_FRAME, "", 1) == 1);

    CFRunLoopObserverRef observer = CFRunLoopObserverCreateWithHandler(
        NULL, kCFRunLoopBeforeWaiting, true, 0, ^(CFRunLoopObserverRef unused, CFRunLoopActivity activity) {
            if (asked_to_draw) {
                asked_to_draw = false;
                draw(renderer, target);
            }
        });
    CFRunLoopAddObserver(CFRunLoopGetMain(), observer, kCFRunLoopCommonModes);
    CFRunLoopRun();
}

static void measure(const char *path) {
    enum { COUNT = 200 };
    double times[COUNT];
    Samples samples = {times, COUNT};
    app_prepare();
    window_open();
    Renderer *renderer = [window_view() valueForKey:@"renderer"];
    double start = milliseconds();
    app_start(&path, 1);
    app_resize(1400, 900, 2);
    app_set_active(true);
    printf("    %-22s        %7.1f ms\n", "open", milliseconds() - start);

    id<MTLTexture> target = make_target(renderer, 2800, 1800);
    draw(renderer, target);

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

static void measure_apart(const char *self, const char *label, const char *path) {
    printf("  %s\n", label);
    fflush(stdout);
    char *const arguments[] = {(char *)self, "--measure", (char *)path, NULL};
    pid_t child;
    int status;
    CHECK(posix_spawn(&child, self, NULL, NULL, arguments, environ) == 0);
    CHECK(waitpid(child, &status, 0) == child && status == 0);
}

static pid_t start_launch(const char *self, const char *path, double *time) {
    int ends[2];
    CHECK(pipe(ends) == 0 && fcntl(ends[0], F_SETFD, FD_CLOEXEC) == 0 && ends[1] != FIRST_FRAME);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, ends[1], FIRST_FRAME);
    posix_spawn_file_actions_addclose(&actions, ends[1]);
    char *const arguments[] = {(char *)self, "--launch", (char *)path, NULL};
    pid_t child;
    double start = milliseconds();
    CHECK(posix_spawn(&child, self, &actions, NULL, arguments, environ) == 0);
    close(ends[1]);
    struct pollfd first_frame = {.fd = ends[0], .events = POLLIN};
    char byte;
    CHECK(poll(&first_frame, 1, 10000) == 1 && read(ends[0], &byte, 1) == 1);
    *time = milliseconds() - start;
    close(ends[0]);
    posix_spawn_file_actions_destroy(&actions);

    return child;
}

static void measure_launch(const char *self, const char *path) {
    enum { COUNT = 20 };
    double times[COUNT];

    for (int i = 0; i < COUNT; i++) {
        stop(start_launch(self, path, &times[i]));
    }

    report("first frame", (Samples){times, COUNT});
    double time;
    pid_t child = start_launch(self, path, &time);
    measure_rest(child);
    stop(child);
}

int main(int count, char **arguments) {
    @autoreleasepool {
        CHECK(!can_reach_screen());
        CHECK(count > 1);
        [NSApplication sharedApplication];
        // macOS keeps the frame in the preferences of whoever runs this, also if HOME is another folder.
        method_setImplementation(class_getInstanceMethod(NSWindow.class, @selector(setFrameAutosaveName:)),
                                 (IMP)forget_frame);

        if (strcmp(arguments[1], "--launch") == 0) {
            launch(arguments[2]);
        }

        if (strcmp(arguments[1], "--measure") == 0) {
            measure(arguments[2]);
            return 0;
        }

        char path[4096];
        use_c(arguments[1]);
        snprintf(path, sizeof path, "%s/file.c", arguments[1]);
        make_file(path, 1, false);
        printf("  launch with a 1 MB file, up to the first frame\n");
        fflush(stdout);
        measure_launch(arguments[0], path);
        measure_apart(arguments[0], "1 MB file", path);
        make_file(path, 100, false);
        measure_apart(arguments[0], "100 MB file", path);
        make_file(path, 1024, false);
        measure_apart(arguments[0], "1 GB file", path);
        make_file(path, 50, true);
        measure_apart(arguments[0], "50 MB on a single line", path);
        unlink(path);
        return 0;
    }
}
