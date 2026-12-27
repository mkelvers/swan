#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <CoreServices/CoreServices.h>
#import <Foundation/Foundation.h>
#include <fcntl.h>
#include <limits.h>
#include <unistd.h>

#define LATENCY 0.1

struct PlatformWatch {
    FSEventStreamRef stream;
    char *folder;
    char real[PATH_MAX]; // The system reports paths without links.
    void (*changed)(void *context, const char *path);
    void *context;
};

static bool find_real(const char *folder, char real[PATH_MAX]) {
    int file = open(folder, O_RDONLY | O_CLOEXEC | O_DIRECTORY);
    bool found = file >= 0 && fcntl(file, F_GETPATH, real) == 0;

    if (file >= 0) {
        close(file);
    }

    return found;
}

static void report(PlatformWatch *watch, const char *path) {
    size_t length = strlen(watch->real);
    length -= length == 1; // The root of the disk ends with its slash.
    const char *rest = strncmp(path, watch->real, length) == 0 && path[length] == '/' ? path + length + 1 : "";
    size_t rest_length = strlen(rest);
    rest_length -= rest_length > 0 && rest[rest_length - 1] == '/';

    // A path from outside means that the folder itself moved, or that the system lost count.
    if (rest_length == 0) {
        watch->changed(watch->context, watch->folder);
        return;
    }

    bool ends = watch->folder[strlen(watch->folder) - 1] == '/';
    size_t size = strlen(watch->folder) + rest_length + 2;
    char *reported = allocate(size);
    snprintf(reported, size, "%s%s%.*s", watch->folder, ends ? "" : "/", (int)rest_length, rest);
    watch->changed(watch->context, reported);
    free(reported);
}

static void hear(ConstFSEventStreamRef stream, void *context, size_t count, void *paths,
                 const FSEventStreamEventFlags *flags, const FSEventStreamEventId *identifiers) {
    for (size_t i = 0; i < count; i++) {
        report(context, ((const char **)paths)[i]);
    }
}

PlatformWatch *platform_watch(const char *folder, void (*changed)(void *context, const char *path), void *context) {
    PlatformWatch *watch = allocate(sizeof *watch);
    *watch = (PlatformWatch){.changed = changed, .context = context};

    if (!find_real(folder, watch->real)) {
        free(watch);
        return NULL;
    }

    NSString *real = CFBridgingRelease(CFStringCreateWithFileSystemRepresentation(NULL, watch->real));

    if (!real) {
        free(watch);
        return NULL;
    }

    FSEventStreamContext own = {.info = watch};
    FSEventStreamCreateFlags flags = kFSEventStreamCreateFlagNoDefer | kFSEventStreamCreateFlagWatchRoot;
    watch->stream = FSEventStreamCreate(NULL, hear, &own, (__bridge CFArrayRef) @[ real ],
                                        kFSEventStreamEventIdSinceNow, LATENCY, flags);

    if (!watch->stream) {
        free(watch);
        return NULL;
    }

    watch->folder = duplicate(folder);
    FSEventStreamSetDispatchQueue(watch->stream, dispatch_get_main_queue());

    if (!FSEventStreamStart(watch->stream)) {
        platform_unwatch(watch);
        return NULL;
    }

    return watch;
}

void platform_unwatch(PlatformWatch *watch) {
    if (!watch) {
        return;
    }

    FSEventStreamStop(watch->stream);
    FSEventStreamInvalidate(watch->stream);
    FSEventStreamRelease(watch->stream);
    free(watch->folder);
    free(watch);
}
