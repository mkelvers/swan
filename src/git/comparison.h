#pragma once

#include "endings.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char *text; // NULL if there was no file, or if `opaque` is true. A byte order mark is left out.
    size_t length;
    bool there;
} OldText;
typedef struct {
    char *path;
    OldText old;
    Endings endings; // Of the text on the disk.
    bool gone;
    bool opaque; // A link, a repository, large, converted, or without a text in Git. Its texts can't be compared.
} ComparedFile;
typedef struct {
    ComparedFile *files; // In the order of strcmp.
    size_t count;
    char *branch; // NULL for SINCE_COMMIT.
} Comparison;
typedef enum {
    SINCE_COMMIT,
    SINCE_BRANCH,
} Since;
typedef enum {
    COMPARED,
    NO_REPOSITORY,
    NO_MAIN_BRANCH,
    NO_COPY,
} CompareResult;
// Also counts new files that Git doesn't have yet, but none that it ignores. It waits for Git, so call it in the
// background.
CompareResult compare_files(const char *folder, Since since, Comparison *comparison);
void comparison_free(Comparison *comparison);
#define COMPARED_LIMIT ((size_t)16 * 1024 * 1024)
