#pragma once

#import "view.h"
void window_open(void);
EditorView *window_view(void);
// The caller frees the list, but not the paths in it.
const char **paths_of(NSArray<NSURL *> *urls);
