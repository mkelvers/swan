#pragma once

#import "view.h"
void window_open(void);
EditorView *window_view(void);
// Leaves out what isn't a file. The caller frees the list, but not the paths in it, which last as long as the URLs.
const char **paths_of(NSArray<NSURL *> *urls, size_t *count);
