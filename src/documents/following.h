#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t tab;
    uint64_t revision;
    char *own; // Its path.
    char *rest;
} Follower;
// Find them before the file moves.
typedef struct {
    char *path;
    Follower *list;
    size_t count;
} Followers;
// One for each path.
Followers *find_followers(const char *const *paths, size_t count);
// Whether the path is one of these or inside one, also through a link.
bool is_in_any(const char *const *paths, size_t count, const char *path);
// Whether both are directly in the same folder.
bool are_together(const char *one, const char *other);
bool any_follower_saving(const Followers *followers);
size_t count_unsaved_followers(const Followers *followers);
// Call it after the move.
void move_followers(const Followers *followers, const char *to);
// Doesn't ask about unsaved changes. A tab with newer ones than when it was found, or another path, stays.
void close_followers(const Followers *followers);
void free_followers(Followers *all, size_t count);
// Resolves the links in the folder of the path, but not a link that the path is itself. The caller frees it.
char *real_place(const char *path);
