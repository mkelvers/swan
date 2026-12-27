#pragma once

#include "headers.h"

// Whether a framework of Apple only works in Objective-C. Each is known once it was read, until Swan quits.
typedef enum {
    FRAMEWORK_UNREAD,
    FRAMEWORK_C, // Also if there is no such framework here.
    FRAMEWORK_OBJC,
} Framework;
// The name of a header in it, such as AppKit/AppKit.h.
Framework framework_known(const char *name, size_t length);
// May read hundreds of headers, so call it in the background.
void framework_read(const char *name);
// Whether C can't read a header. What it imports is added, as that can be the reason too.
bool fails_in_c(const char *text, size_t length, Imports *imports);
