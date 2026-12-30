#pragma once

#import <AppKit/AppKit.h>
#include <yyjson.h>

// Does what a person would, by way of the window. Returns NULL, or why it could not be done.
const char *run_input(yyjson_val *input);
// Whether it is several turns of the main thread, such as one for each key.
bool has_turns(yyjson_val *input);
void pump(double seconds);
// Why a menu item can't be used now, or NULL. Only what Swan has written runs.
const char *why_not(NSMenuItem *item);
