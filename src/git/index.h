#pragma once

#include "platform/platform.h"

// Git can write to the index when it only compares files, and locks it for that. Another Git fails if it needs the
// index at that moment, so Swan lets it work on a copy. The copy stays as long as the index is the same, because what
// Git learns about the files is in there.
typedef struct {
    char *folder; // Where the copy is, or NULL. Git also has its lock there.
    char *original; // The index that it was made from, or NULL.
    FileStamp stamp;
} IndexCopy;
// Makes a place for the copy, unless there is one already.
void index_copy_open(IndexCopy *copy);
// The owned path of a copy of the index that the folder has now. It leads nowhere if Git has none yet. Returns NULL if
// the folder isn't in a repository, or if there can't be a copy. It waits for Git, so call it in the background.
char *index_copy_renew(IndexCopy *copy, const char *folder);
void index_copy_close(IndexCopy *copy);
