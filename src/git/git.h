#pragma once

#include "platform/platform.h"

// Runs Git inside the folder, without the program that its repository can choose to watch the files. The rest is as for
// platform_filter, so call it in the background, and only if platform_has_program finds git.
int git_ask(const char *folder, const char *const *arguments, const char *input, size_t length, char **output,
            size_t *output_length);
// What it prints without the last line break, which is owned. NULL if it fails.
char *git_line(const char *folder, const char *const *arguments);
