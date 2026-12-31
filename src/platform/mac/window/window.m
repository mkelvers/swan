#import "window.h"

#import "start_view.h"

#include "app.h"
#include "editor/text/allocate.h"

#include <stdatomic.h>

@interface WindowDelegate : NSObject <NSWindowDelegate>
@end

@implementation WindowDelegate

- (BOOL)windowShouldClose:(NSWindow *)window {
    return app_may_close();
}

- (void)windowDidBecomeKey:(NSNotification *)notification {
    app_set_active(true);
}

- (void)windowDidResignKey:(NSNotification *)notification {
    app_set_active(false);
}

@end

static NSWindow *window;
static WindowDelegate *delegate;
static EditorView *view;
static Renderer *renderer;
static StartView *start_view;

void window_open(void) {
    renderer = [Renderer new];
    view = [[EditorView alloc] initWithRenderer:renderer];
    delegate = [WindowDelegate new];
    NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable |
                              NSWindowStyleMaskResizable;
    window = [[NSWindow alloc] initWithContentRect:view.frame
                                         styleMask:style
                                           backing:NSBackingStoreBuffered
                                             defer:NO];
    window.releasedWhenClosed = NO;
    window.titlebarAppearsTransparent = YES;
    window.tabbingMode = NSWindowTabbingModeDisallowed;
    window.minSize = NSMakeSize(360, 200);
    window.delegate = delegate;
    window.contentView = view;
    [window center];
    [window makeFirstResponder:view];
}

EditorView *window_view(void) {
    return view;
}

const char **paths_of(NSArray<NSURL *> *urls, size_t *count) {
    const char **paths = allocate(urls.count * sizeof *paths);
    *count = 0;

    for (NSURL *url in urls) {
        if (url.isFileURL && url.path.length > 0) {
            paths[(*count)++] = url.fileSystemRepresentation;
        }
    }

    return paths;
}

char *platform_resource(const char *name) {
    return strdup([NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@(name)].fileSystemRepresentation);
}

FontSize platform_font(float points, float scale) {
    return [renderer loadFont:points scale:scale];
}

void platform_redraw(void) {
    view.needsDisplay = YES;
}

void platform_title(const char *path, bool modified) {
    NSString *file = path ? [NSFileManager.defaultManager stringWithFileSystemRepresentation:path length:strlen(path)] : nil;
    window.title = file ? file.lastPathComponent : @"Untitled";
    window.documentEdited = modified;
}

void platform_appearance(Appearance appearance) {
    NSAppearanceName name = appearance == DARK_APPEARANCE ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua;
    NSApp.appearance = appearance == SYSTEM_APPEARANCE ? nil : [NSAppearance appearanceNamed:name];
    [view syncAppearance];
    start_view.needsDisplay = YES;
}

void platform_show_start(void) {
    window.title = @"Swan";
    window.titleVisibility = NSWindowTitleHidden;
    window.documentEdited = NO;

    start_view = start_view ?: [[StartView alloc] initWithFrame:NSZeroRect];
    [view addSubview:start_view];
    [view colorTitleBar];
}

void platform_hide_start(void) {
    [start_view removeFromSuperview];
    window.titleVisibility = NSWindowTitleVisible;
    [view colorTitleBar];
}

void platform_background(void (*work)(void *), void (*done)(void *), void *context) {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        work(context);
        dispatch_async(dispatch_get_main_queue(), ^{
            done(context);
        });
    });
}

void platform_each(void (*work)(void *context, size_t index), void *context, size_t count) {
    // With more threads, the system takes longer to open files.
    enum { THREADS = 4 };
    __block atomic_size_t next = 0;

    dispatch_apply(THREADS, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t thread) {
        for (size_t i = atomic_fetch_add(&next, 1); i < count; i = atomic_fetch_add(&next, 1)) {
            work(context, i);
        }
    });
}

void platform_after(double seconds, void (*callback)(void *), void *context) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(seconds * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        callback(context);
    });
}

void platform_quit(void) {
    [NSApp terminate:nil];
}
