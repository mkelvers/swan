#pragma once

#include "platform/platform.h"

// Runs Git inside the folder, without the program that its repository can choose to watch the files. The rest is as for
// platform_filter, so call it in the background, and only if platform_has_program finds git.
int git_ask(const char *folder, const char *const *arguments, const char *input, size_t length, char **output,
            size_t *output_length);
// For questions that make Git read the index. If that is sparse, Git can add objects even when it only reads, and this
// keeps it from doing that. The index is the path of the one to use, or NULL for Git's own.
int git_ask_index(const char *folder, const char *index, const char *const *arguments, const char *input,
                  size_t length, char **output, size_t *output_length);
// The same for questions that make Git read the files too. It runs none of the programs that the repository can choose
// for that, and fails if one can't be turned off.
int git_ask_unfiltered(const char *folder, const char *index, const char *const *arguments, char **output,
                       size_t *length);
// What it prints without the last line break, which is owned. NULL if it fails.
char *git_line(const char *folder, const char *const *arguments);
// The owned path of what Git keeps for the folder, such as its index, whether it is there or not. NULL if the folder
// isn't in a repository.
char *git_path(const char *folder, const char *name);
