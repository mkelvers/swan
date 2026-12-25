#import "window.h"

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

char *platform_paste(size_t *length) {
    NSString *string = [NSPasteboard.generalPasteboard stringForType:NSPasteboardTypeString];
    NSData *text = [string dataUsingEncoding:NSUTF8StringEncoding allowLossyConversion:YES];

    if (text.length == 0) {
        return NULL;
    }

    char *copy = malloc(text.length);

    if (copy) {
        *length = text.length;
        memcpy(copy, text.bytes, text.length);
    }

    return copy;
}

void platform_copy(const char *text, size_t length) {
    NSString *string = [[NSString alloc] initWithBytes:text length:length encoding:NSUTF8StringEncoding];

    // A file with damaged characters should still be possible to copy from.
    if (!string) {
        string = [[NSString alloc] initWithBytes:text length:length encoding:NSISOLatin1StringEncoding];
    }

    [NSPasteboard.generalPasteboard clearContents];
    [NSPasteboard.generalPasteboard setString:string forType:NSPasteboardTypeString];
}

char *platform_choose_open(void) {
    NSOpenPanel *panel = [NSOpenPanel openPanel];

    return [panel runModal] == NSModalResponseOK ? strdup(panel.URL.fileSystemRepresentation) : NULL;
}

char *platform_choose_save(const char *suggested) {
    NSSavePanel *panel = [NSSavePanel savePanel];
    panel.nameFieldStringValue = @(suggested);

    return [panel runModal] == NSModalResponseOK ? strdup(panel.URL.fileSystemRepresentation) : NULL;
}

int platform_ask(const char *title, const char *detail, const char *const *buttons, int count) {
    NSAlert *alert = [NSAlert new];
    alert.messageText = @(title) ?: @"";
    alert.informativeText = @(detail) ?: @"";

    for (int i = 0; i < count; i++) {
        [alert addButtonWithTitle:@(buttons[i])];
    }

    return (int)([alert runModal] - NSAlertFirstButtonReturn);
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
