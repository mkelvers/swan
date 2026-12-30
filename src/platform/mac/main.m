#import "menus.h"
#import "platform/mac/window/window.h"

#include "app.h"

@interface AppDelegate : NSObject <NSApplicationDelegate>
@end

@implementation AppDelegate {
    NSArray<NSURL *> *_urls;
    BOOL _started;
}

- (instancetype)initWithURLs:(NSArray<NSURL *> *)urls {
    self = [super init];
    _urls = urls;

    return self;
}

- (void)applicationWillFinishLaunching:(NSNotification *)notification {
    build_menus();
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    // Showing the window last means that it appears with the file already in it.
    app_prepare();
    window_open();
    // Not in window_open, which the tests use too: macOS would write their windows into the preferences of the user.
    [window_view().window setFrameAutosaveName:@"Editor"];
    size_t count;
    const char **paths = paths_of(_urls, &count);
    app_start(paths, count);
    free(paths);
    [window_view() syncWithWindow];
    _started = YES;
    // Only now, so that the window appears with the file already in it.
    [NSApp activateIgnoringOtherApps:YES];
    [window_view().window makeKeyAndOrderFront:nil];
}

- (void)application:(NSApplication *)application openURLs:(NSArray<NSURL *> *)urls {
    if (!_started) {
        _urls = urls;
        return;
    }

    [window_view().window makeKeyAndOrderFront:nil];
    size_t count;
    const char **paths = paths_of(urls, &count);
    app_open_all(paths, count);
    free(paths);
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)application {
    return YES;
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)application {
    return app_may_close() ? NSTerminateNow : NSTerminateCancel;
}

- (BOOL)applicationSupportsSecureRestorableState:(NSApplication *)application {
    return YES;
}

@end

int main(int count, char **arguments) {
    @autoreleasepool {
        NSArray<NSURL *> *urls = @[];

        if (count > 1) {
            urls = @[ [NSURL fileURLWithPath:@(arguments[1])] ];
        }

        // Otherwise the system would open the same argument a second time.
        [NSUserDefaults.standardUserDefaults registerDefaults:@{@"NSTreatUnknownArgumentsAsOpen" : @"NO"}];
        NSApplication *app = NSApplication.sharedApplication;
        AppDelegate *delegate = [[AppDelegate alloc] initWithURLs:urls];
        app.activationPolicy = NSApplicationActivationPolicyRegular;
        app.delegate = delegate;
        [app run];
    }
}
