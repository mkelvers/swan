#import <AppKit/AppKit.h>

#include "editor/text/allocate.h"
#include "editor/text/unicode.h"
#include "platform/platform.h"

static NSInteger cut_count = -1; // The change count of the clipboard when files were last cut.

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
        char *repaired = unicode_repair(text, length, &length);
        string = [[NSString alloc] initWithBytesNoCopy:repaired
                                                length:length
                                              encoding:NSUTF8StringEncoding
                                          freeWhenDone:YES];
    }

    [NSPasteboard.generalPasteboard clearContents];
    [NSPasteboard.generalPasteboard setString:string forType:NSPasteboardTypeString];
}

void platform_copy_files(const char *const *paths, size_t count, bool cut) {
    NSMutableArray<NSURL *> *urls = [NSMutableArray new];

    for (size_t i = 0; i < count; i++) {
        [urls addObject:[NSURL fileURLWithFileSystemRepresentation:paths[i] isDirectory:NO relativeToURL:nil]];
    }

    NSPasteboard *clipboard = NSPasteboard.generalPasteboard;
    [clipboard clearContents];
    [clipboard writeObjects:urls];
    cut_count = cut ? clipboard.changeCount : -1;
}

static NSDictionary *only_files(void) {
    return @{NSPasteboardURLReadingFileURLsOnlyKey : @YES};
}

bool platform_has_files(void) {
    return [NSPasteboard.generalPasteboard canReadObjectForClasses:@[ NSURL.class ] options:only_files()];
}

char **platform_paste_files(size_t *count, bool *cut) {
    NSPasteboard *clipboard = NSPasteboard.generalPasteboard;
    NSArray<NSURL *> *urls = [clipboard readObjectsForClasses:@[ NSURL.class ] options:only_files()];
    *cut = clipboard.changeCount == cut_count;
    *count = urls.count;

    if (urls.count == 0) {
        return NULL;
    }

    char **paths = allocate(urls.count * sizeof *paths);

    for (NSUInteger i = 0; i < urls.count; i++) {
        paths[i] = duplicate(urls[i].fileSystemRepresentation);
    }

    return paths;
}
