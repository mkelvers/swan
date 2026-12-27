#import "window.h"

#include "platform/platform.h"

// An open panel is a save panel too.
static void begin_in(NSSavePanel *panel, const char *folder) {
    if (folder) {
        panel.directoryURL = [NSURL fileURLWithFileSystemRepresentation:folder isDirectory:YES relativeToURL:nil];
    }
}

char *platform_choose_open(const char *folder) {
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.canChooseDirectories = YES;
    begin_in(panel, folder);

    return [panel runModal] == NSModalResponseOK ? strdup(panel.URL.fileSystemRepresentation) : NULL;
}

char *platform_choose_save(const char *folder, const char *suggested) {
    NSSavePanel *panel = [NSSavePanel savePanel];
    begin_in(panel, folder);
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

    NSWindow *window = window_view().window;

    // A window has one sheet at a time, and a question can come while another is open.
    if (!window.visible || window.attachedSheet) {
        return (int)([alert runModal] - NSAlertFirstButtonReturn);
    }

    [alert beginSheetModalForWindow:window
                  completionHandler:^(NSModalResponse answer) {
                      [NSApp stopModalWithCode:answer];
                  }];

    return (int)([NSApp runModalForWindow:alert.window] - NSAlertFirstButtonReturn);
}
