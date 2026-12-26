#import <AppKit/AppKit.h>

#include "platform/platform.h"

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
