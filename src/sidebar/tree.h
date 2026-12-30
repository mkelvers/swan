#pragma once

#include "git/changes.h"
#include "platform/platform.h"

typedef struct {
    char *path;
    uint64_t path_hash;
    size_t depth;
    bool folder;
    bool open;
    int64_t file; // As in its FileStamp.
    bool apart; // A link, or an open folder with a repository of its own. Git has to be asked from inside it.
    bool ignored; // By Git, as far as is known.
    GitState state; // Known as well as that is.
    bool selected;
} TreeRow;
// The contents of a folder as they show in a list, where those of an open folder come right after it.
typedef struct {
    TreeRow *rows;
    size_t count;
    size_t capacity;
    uint64_t version; // Another one after rows came, went, moved, opened or closed.
} Tree;
// Starts again, with every folder closed.
bool tree_read(Tree *tree, const char *folder, char error[ERROR_LIMIT]);
// The folder stays closed if it can't be read.
bool tree_open(Tree *tree, size_t index, char error[ERROR_LIMIT]);
void tree_close(Tree *tree, size_t index);
// Reads everything again. Open folders stay open, unless they can't be read any more, and rows stay selected and as
// Git had them.
void tree_refresh(Tree *tree, const char *folder);
// These follow what was done on the disk, without reading the folder again. A path gets a row only if the folder that it
// is in is open.
void tree_add(Tree *tree, const char *folder, const char *path);
void tree_remove(Tree *tree, const char *const *paths, size_t count);
void tree_move(Tree *tree, const char *folder, const char *from, const char *to);
// Takes over what Git said about the rows that are in both.
void tree_learn(Tree *tree, const Tree *answer);
// Replaces the rows with those of a copy that was refreshed, and takes them. What Git said and what is selected stays.
void tree_take(Tree *tree, Tree *refreshed);
Tree tree_copy(const Tree *tree);
void tree_free(Tree *tree);
