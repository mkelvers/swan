#import "menus.h"
#import "platform/mac/window/window.h"

#include "app.h"

@interface AppDelegate : NSObject <NSApplicationDelegate>
@end

@implementation AppDelegate {
    NSString *_path;
    BOOL _started;
}

- (instancetype)initWithPath:(NSString *)path {
    self = [super init];
    _path = path;

    return self;
}

- (void)applicationWillFinishLaunching:(NSNotification *)notification {
    build_menus();
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    // Showing the window last means that it appears with the file already in it.
    window_open();
    app_start(_path.fileSystemRepresentation);
    [window_view() syncWithWindow];
    _started = YES;
    [NSApp activateIgnoringOtherApps:YES];
    [window_view().window makeKeyAndOrderFront:nil];
}

- (void)application:(NSApplication *)application openURLs:(NSArray<NSURL *> *)urls {
    if (!_started) {
        _path = urls.firstObject.path;
        return;
    }

    [window_view().window makeKeyAndOrderFront:nil];
    app_open(urls.firstObject.fileSystemRepresentation);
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
        NSString *path = nil;

        if (count > 1) {
            path = [NSURL fileURLWithPath:@(arguments[1])].path;
        }

        // Otherwise the system would open the same argument a second time.
        [NSUserDefaults.standardUserDefaults registerDefaults:@{@"NSTreatUnknownArgumentsAsOpen" : @"NO"}];
        NSApplication *app = NSApplication.sharedApplication;
        AppDelegate *delegate = [[AppDelegate alloc] initWithPath:path];
        app.activationPolicy = NSApplicationActivationPolicyRegular;
        app.delegate = delegate;
        [app run];
    }
}
