#import <AppKit/AppKit.h>

#include "platform.h"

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
