#pragma once

#include "endings.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char *text; // NULL if there is none, or if it isn't shown. A byte order mark is left out.
    size_t length;
    bool there;
} OldText;
// A file that differs from a commit.
typedef struct {
    char *path;
    OldText old;
    Endings endings; // Of the text on the disk.
    bool gone;   // It isn't there any more.
    bool opaque; // A link, a repository, large, converted, or without a text in Git. Only its name is of use.
} ComparedFile;
typedef struct {
    ComparedFile *files; // In the order of strcmp.
    size_t count;
    char *branch; // The one that the commit was found with, or NULL.
} Comparison;
typedef enum {
    SINCE_COMMIT, // The last one.
    SINCE_BRANCH, // The one where the current branch left the main one.
} Since;
typedef enum {
    COMPARED,
    NO_REPOSITORY,
    NO_MAIN_BRANCH,
    NO_COPY, // Of the index, which Git needs.
} CompareResult;
// Also counts new files that Git doesn't have yet, but none that it ignores. It waits for Git, so call it in the
// background.
CompareResult compare_files(const char *folder, Since since, Comparison *comparison);
void comparison_free(Comparison *comparison);
#define COMPARED_LIMIT ((size_t)16 * 1024 * 1024)
