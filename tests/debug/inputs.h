#pragma once

#import <AppKit/AppKit.h>
#include <yyjson.h>

// Returns NULL, or why it could not be done.
const char *run_input(yyjson_val *input);
// The caller must not begin a turn around these, because each begins its own, such as one for each key.
bool has_turns(yyjson_val *input);
// NULL if the item can be used now. Only what Swan has written may run.
const char *why_not(NSMenuItem *item);
