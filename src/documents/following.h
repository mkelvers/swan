#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t tab;
    uint64_t revision;
    char *path;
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
bool any_follower_saving(const Followers *followers);
size_t count_unsaved_followers(const Followers *followers);
// Call it after the move.
void move_followers(const Followers *followers, const char *to);
// Doesn't ask about unsaved changes. A tab with newer ones than when it was found, or another path, stays.
void close_followers(const Followers *followers);
void free_followers(Followers *all, size_t count);
