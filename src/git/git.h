#pragma once

#include "platform/platform.h"

// Runs Git inside the folder, without the program that its repository can choose to watch the files. The rest is as for
// platform_filter, so call it in the background, and only if platform_has_program finds git.
int git_ask(const char *folder, const char *const *arguments, const char *input, size_t length, char **output,
            size_t *output_length);
// What it prints without the last line break, which is owned. NULL if it fails.
char *git_line(const char *folder, const char *const *arguments);
// Where Git has what belongs to a folder.
typedef struct {
    const char *folder;
    char *objects;
    char *index;  // It may not be there.
    char *prefix; // The path from the top of the repository, which ends with a slash or is empty.
} GitPlace;
// Returns false if the folder isn't in a repository. The path of the folder has to stay until it is closed.
bool git_open(const char *folder, GitPlace *place);
void git_close(GitPlace *place);
// For questions that make Git read the index. If that is sparse, Git can add objects even when it only reads, and this
// keeps it from doing that. The copy is the path of the index to use, or NULL for Git's own.
int git_ask_index(const GitPlace *place, const char *copy, const char *const *arguments, const char *input,
                  size_t length, char **output, size_t *output_length);
// The same for questions that make Git read the files too. It runs none of the programs that the repository can choose
// for that, and fails if one can't be turned off.
int git_ask_unfiltered(const GitPlace *place, const char *copy, const char *const *arguments, char **output,
                       size_t *length);
