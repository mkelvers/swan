#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t tab;
    char *rest; // What comes after the path in the path of the tab.
} Follower;
// The tabs of a file, or of everything in a folder. They have to be found before it moves.
typedef struct {
    char *path;
    Follower *list;
    size_t count;
} Followers;
Followers find_followers(const char *path);
bool any_follower_saving(const Followers *followers);
size_t count_unsaved_followers(const Followers *followers);
// After it has moved. They keep their text, with its unsaved changes.
void move_followers(const Followers *followers, const char *to);
// Doesn't ask about unsaved changes.
void close_followers(const Followers *followers);
void free_followers(Followers *followers);
// The path with the links in its folder resolved, but not a link that it is itself.
char *real_place(const char *path);
