#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t tab;
    char *rest; // What the path of the tab has after the path that moves.
} Follower;
// The tabs of a file, or of everything in a folder. Find them before it moves.
typedef struct {
    char *path;
    Follower *list;
    size_t count;
} Followers;
Followers find_followers(const char *path);
bool any_follower_saving(const Followers *followers);
size_t count_unsaved_followers(const Followers *followers);
// Call it after the move. The tabs keep their unsaved changes.
void move_followers(const Followers *followers, const char *to);
// Doesn't ask about unsaved changes.
void close_followers(const Followers *followers);
void free_followers(Followers *followers);
// Resolves the links in the folder of the path, but not a link that the path is itself. The caller frees it.
char *real_place(const char *path);
