#import "window.h"

#import "start_view.h"

#include "app.h"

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
    [window setFrameAutosaveName:@"Editor"];
    [window makeFirstResponder:view];
}

EditorView *window_view(void) {
    return view;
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
    window.representedURL = file ? [NSURL fileURLWithPath:file] : nil;
    window.documentEdited = modified;
}

void platform_show_start(const char *folder) {
    platform_title(folder, false);

    if (!folder) {
        window.title = @"Swan";
        window.titleVisibility = NSWindowTitleHidden;
    }

    start_view = start_view ?: [[StartView alloc] initWithFrame:NSZeroRect];
    [view addSubview:start_view];
}

void platform_hide_start(void) {
    [start_view removeFromSuperview];
    window.titleVisibility = NSWindowTitleVisible;
}

void platform_background(void (*work)(void *), void (*done)(void *), void *context) {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        work(context);
        dispatch_async(dispatch_get_main_queue(), ^{
            done(context);
        });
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
