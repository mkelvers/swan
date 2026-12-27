#import <Foundation/Foundation.h>

#include "editor/text/allocate.h"
#include "platform/platform.h"

bool platform_trash(const char *path, char **where, char error[ERROR_LIMIT]) {
    NSURL *url = [NSURL fileURLWithFileSystemRepresentation:path isDirectory:NO relativeToURL:nil];
    NSURL *place = nil;
    NSError *problem = nil;

    if (![NSFileManager.defaultManager trashItemAtURL:url resultingItemURL:&place error:&problem] || !place) {
        const char *reason = problem.localizedDescription.UTF8String;
        snprintf(error, ERROR_LIMIT, "%s", reason ? reason : "It can’t go to the Trash.");
        return false;
    }

    *where = duplicate(place.fileSystemRepresentation);

    return true;
}
