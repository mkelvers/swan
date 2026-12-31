#pragma once

#include <stdbool.h>
#include <stddef.h>

// Paths as they are written and where they really are, in order. Case doesn't count, because most disks ignore it.
typedef struct {
    char **list;
    size_t count;
} Paths;
// Leaves out those that are NULL. Asks the disk once for each folder.
Paths find_paths(const char *const *list, size_t count);
// Whether the path is one of the paths or inside one, also through a link.
bool is_in_paths(const Paths *paths, const char *path);
// Whether any of them is one of the paths or inside one. Doesn't ask the disk.
bool any_in_paths(const Paths *some, const Paths *paths);
void release_paths(Paths *paths);
// Whether both are directly in the same folder.
bool are_together(const char *one, const char *other);
// For files that aren't there, as the disk can't tell then. Case doesn't count, and links do.
bool would_be_same(const char *one, const char *other);
// Resolves the links in the folder of the path, but not a link that the path is itself. The caller frees it.
char *real_place(const char *path);
// The caller frees it. If nothing is there, it is where the path would be.
char *real_path(const char *path);
