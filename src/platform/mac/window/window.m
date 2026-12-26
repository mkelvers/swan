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

// The view with the text begins below the title bar, which full screen doesn't have.
static NSView *make_content(void) {
    NSView *content = [NSView new];
    TitleStrip *strip = [TitleStrip new];
    view.titleStrip = strip;

    for (NSView *part in @[ strip, view ]) {
        part.translatesAutoresizingMaskIntoConstraints = NO;
        [content addSubview:part];
        [part.leadingAnchor constraintEqualToAnchor:content.leadingAnchor].active = YES;
        [part.trailingAnchor constraintEqualToAnchor:content.trailingAnchor].active = YES;
    }

    [strip.topAnchor constraintEqualToAnchor:content.topAnchor].active = YES;
    [strip.bottomAnchor constraintEqualToAnchor:view.topAnchor].active = YES;
    [view.topAnchor constraintEqualToAnchor:content.safeAreaLayoutGuide.topAnchor].active = YES;
    [view.bottomAnchor constraintEqualToAnchor:content.bottomAnchor].active = YES;

    return content;
}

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
    // After its size is set, so that the title bar comes on top of it.
    NSRect frame = window.frame;
    window.styleMask |= NSWindowStyleMaskFullSizeContentView;
    [window setFrame:frame display:NO];
    window.contentView = make_content();
    [window layoutIfNeeded];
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
    window.documentEdited = modified;
}

void platform_show_start(void) {
    window.title = @"Swan";
    window.titleVisibility = NSWindowTitleHidden;
    window.documentEdited = NO;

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
